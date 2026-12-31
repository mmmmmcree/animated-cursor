#pragma once

#ifdef _WIN32

#include "gpu/gpu_device.h"
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dcomp.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ac::gpu::d3d12_detail {

using Microsoft::WRL::ComPtr;

inline constexpr uint32_t kMaxSrvDescriptors = 512;
inline constexpr uint64_t kUploadHeapBytes = 16u * 1024u * 1024u; // 16 MB persistent ring (8 MB/frame)
inline constexpr uint32_t kFrameCount = 2;
inline constexpr uint64_t kWhiteTexKey = 0x00000000FFFFFFFFULL;
inline constexpr uint64_t kPrivateTexKeyBase = 0x4000000000000000ULL;
inline constexpr uint64_t kImGuiTexKeyBase = 0x8000000000000000ULL;

inline size_t alignUp(size_t val, size_t align) {
    return (val + align - 1u) & ~(align - 1u);
}

using FnD3D12CreateDevice = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
using FnCreateDXGIFactory1 = HRESULT(WINAPI*)(REFIID, void**);
using FnDCompositionCreateDevice = HRESULT(WINAPI*)(IDXGIDevice*, REFIID, void**);
using FnD3DCompile = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*,
                                      ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT,
                                      ID3DBlob**, ID3DBlob**);

struct GpuDlls {
    HMODULE d3d12 = nullptr;
    HMODULE dxgi = nullptr;
    HMODULE dcomp = nullptr;
    HMODULE d3dcompiler = nullptr;
    FnD3D12CreateDevice createDevice = nullptr;
    FnCreateDXGIFactory1 createFactory = nullptr;
    FnDCompositionCreateDevice createDComp = nullptr;
    FnD3DCompile compile = nullptr;

    bool load();
    ~GpuDlls();
};

struct CachedTex {
    ComPtr<ID3D12Resource> res;
    uint32_t srvSlot = 0;
    int width = 0;
    int height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM;
    uint64_t lastUsedFrame = 0;
};

struct CachedMesh3D {
    ComPtr<ID3D12Resource> vb;
    ComPtr<ID3D12Resource> ib;
    D3D12_VERTEX_BUFFER_VIEW vbView{};
    D3D12_INDEX_BUFFER_VIEW ibView{};
    uint32_t vertCount = 0;
    uint32_t indexCount = 0;
    uint64_t lastUsedFrame = 0;
};

struct TextureSubRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct UploadSlice {
    ID3D12Resource* resource = nullptr;
    uint8_t* cpuPtr = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS gpuAddr = 0;
    size_t offset = 0;
    bool valid() const { return resource != nullptr && cpuPtr != nullptr; }
};

struct ImGuiDrawParams {
    ID3D12GraphicsCommandList* cmd = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
    int width = 0;
    int height = 0;
    ImDrawData* drawData = nullptr;
    const Canvas2D* previewCanvas = nullptr;
    uint64_t previewTexId = 0;
    uint64_t previewTexKey = 0;
    uint64_t previewRevision = 0;
    uint64_t* lastPreviewRevision = nullptr;
    std::unordered_set<uint64_t>* ownedTexKeys = nullptr;
    uint32_t clearColorBgra = 0xFF1C1923u;
};

struct RetiredResource {
    ComPtr<ID3D12Resource> res;
    uint64_t fence = 0;
};

struct RetiredSrv {
    uint32_t slot = 0;
    uint64_t fence = 0;
};

class D3D12GpuDevice final : public IGpuDevice {
public:
    ~D3D12GpuDevice() override;

    bool init();
    bool isAvailable() const override { return available_ && !deviceLost_; }
    std::string backendName() const override { return "D3D12"; }
    std::string adapterName() const override { return adapterName_; }

    std::unique_ptr<IGpuOverlaySurface> createOverlaySurface(
        void* nativeInstance, const wchar_t* className, bool releaseOnHide) override;
    std::unique_ptr<IGpuUiSurface> createUiSurface(void* nativeHwnd) override;

    void trimUnusedTextures() override;
    bool ensureDogSdf3DPipeline();
    bool renderSceneToCanvasForTest(const GpuFrameScene& scene,
                                    Canvas2D& outCanvas,
                                    double* outGpuMs = nullptr) override;
    bool renderImGuiToCanvasForTest(ImDrawData* drawData,
                                    const Canvas2D* previewCanvas,
                                    uint64_t previewTexId,
                                    uint32_t clearColorBgra,
                                    Canvas2D& outCanvas,
                                    double* outGpuMs = nullptr) override;

    ID3D12Device* device() const { return device_.Get(); }
    ID3D12CommandQueue* queue() const { return queue_.Get(); }
    IDXGIFactory4* factory() const { return factory_.Get(); }
    IDCompositionDevice* dcomp() const { return dcomp_.Get(); }
    D3D12_GPU_DESCRIPTOR_HANDLE srvGpuHandle(uint32_t slot) const;
    D3D12_CPU_DESCRIPTOR_HANDLE srvCpuHandle(uint32_t slot) const;

    uint64_t allocPrivateTexKey() { return nextPrivateTexKey_++; }
    uint64_t nextFenceValue() const { return fenceValue_ + 1u; }
    bool isDeviceLost() const { return deviceLost_; }
    bool checkDeviceLost(HRESULT hr);
    void markDeviceLost();

    bool beginFrame(ID3D12GraphicsCommandList*& outCmd);
    uint64_t submitFrame(bool waitForCompletion);
    void waitForFence(uint64_t targetVal);
    void waitForGpuIdle();

    UploadSlice allocUpload(size_t bytes, size_t alignment);
    CachedTex* findTexture(uint64_t key);
    CachedTex* ensureTexture(uint64_t key, int w, int h, DXGI_FORMAT fmt,
                             const uint8_t* src, size_t srcRowBytes,
                             bool alwaysReupload, ID3D12GraphicsCommandList* cmd);
    CachedTex* updateTextureSubRect(uint64_t key, int w, int h, DXGI_FORMAT fmt,
                                    const uint8_t* src, size_t srcRowBytes,
                                    const TextureSubRect& rect, ID3D12GraphicsCommandList* cmd);
    void releaseTexture(uint64_t key, bool gpuIsIdle = false);

    bool createOrResizeDepthBuffer(int w, int h,
                                   ComPtr<ID3D12Resource>& depthBuf,
                                   ComPtr<ID3D12DescriptorHeap>& dsvHeap,
                                   int& curW, int& curH);

    void transition(ID3D12GraphicsCommandList* cmd, ID3D12Resource* res,
                    D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);
    void recordSceneDraws(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                          const D3D12_CPU_DESCRIPTOR_HANDLE* dsv,
                          const GpuFrameScene& scene);
    void recordCanvasBlit(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                          int viewW, int viewH, const CachedTex& tex, float globalAlpha,
                          bool clearTarget = true);
    bool recordImGuiDraws(const ImGuiDrawParams& params);

    ID3D12PipelineState* psoUi() const { return psoUi_.Get(); }
    uint32_t whiteTexSlot() const { return whiteTexSlot_; }

private:
    void trimUnusedTexturesInternal(bool clearActiveStaging);
    void waitForGpuIdleInternal(bool clearActiveStaging);
    bool selectHardwareAdapter(ComPtr<IDXGIAdapter1>& outAdapter) const;
    ComPtr<ID3DBlob> compileShader(const char* src, const char* target, UINT optFlag, const char* entry = "main") const;
    bool createGraphicsPso(D3D12_SHADER_BYTECODE vs, D3D12_SHADER_BYTECODE ps,
                           const D3D12_INPUT_ELEMENT_DESC* elems, UINT numElems,
                           D3D12_CULL_MODE cullMode, bool depthEnable, bool frontCcw,
                           ComPtr<ID3D12PipelineState>& out);
    bool createGraphicsPso(ID3DBlob* vs, ID3DBlob* ps, const D3D12_INPUT_ELEMENT_DESC* elems, UINT numElems,
                           D3D12_CULL_MODE cullMode, bool depthEnable, bool frontCcw,
                           ComPtr<ID3D12PipelineState>& out);
    bool compilePipelines();
    uint32_t allocSrvSlot();
    void retireResource(ComPtr<ID3D12Resource> res, uint64_t fence);
    void retireSrvSlot(uint32_t slot, uint64_t fence);
    void reclaimRetired();
    UploadSlice allocTransientStaging(size_t bytes);
    CachedTex* uploadTextureRegion(CachedTex& tex, const uint8_t* src, size_t srcRowBytes,
                                   const TextureSubRect& rect, ID3D12GraphicsCommandList* cmd);
    CachedMesh3D* ensureMesh3D(const GpuMesh3DSubmesh& sm, ID3D12GraphicsCommandList* cmd);
    bool resolveMesh3DViews(const GpuMesh3DSubmesh& sm, ID3D12GraphicsCommandList* cmd,
                            D3D12_VERTEX_BUFFER_VIEW& outVbv, D3D12_INDEX_BUFFER_VIEW& outIbv);
    void drawMeshes2DPass(ID3D12GraphicsCommandList* cmd, float viewW, float viewH, float globalAlpha,
                          const std::vector<GpuMesh2DCmd>& meshes, uint8_t layerPass);
    void drawMeshes3DPass(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                          const D3D12_CPU_DESCRIPTOR_HANDLE& dsv, float globalAlpha,
                          const std::vector<GpuMesh3DCmd>& meshes);
    bool ensureMeshTarget(int width, int height);

    GpuDlls dlls_;
    ComPtr<IDXGIFactory4> factory_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<IDCompositionDevice> dcomp_;

    ComPtr<ID3D12CommandAllocator> allocs_[kFrameCount];
    ComPtr<ID3D12GraphicsCommandList> cmdList_;
    ComPtr<ID3D12Fence> fence_;
    HANDLE fenceEvent_ = nullptr;
    uint64_t fenceValue_ = 0;
    uint64_t slotFence_[kFrameCount]{};
    std::vector<ComPtr<ID3D12Resource>> frameStagingBuffers_[kFrameCount];
    uint32_t frameIdx_ = 0;
    uint64_t frameCounter_ = 1;

    ComPtr<ID3D12DescriptorHeap> srvHeap_;
    uint32_t srvInc_ = 0;
    std::vector<uint32_t> freeSrvs_;
    std::vector<RetiredResource> retiredResources_;
    std::vector<RetiredSrv> retiredSrvs_;

    ComPtr<ID3D12Resource> uploadBuf_;
    uint8_t* uploadPtr_ = nullptr;
    size_t uploadCursor_ = 0;

    ComPtr<ID3D12RootSignature> rootSig_;
    ComPtr<ID3D12PipelineState> psoShadow_;
    ComPtr<ID3D12PipelineState> psoParticle_;
    ComPtr<ID3D12PipelineState> psoVolumetric_;
    ComPtr<ID3D12PipelineState> psoUi_;
    ComPtr<ID3D12PipelineState> psoMesh2D_;
    ComPtr<ID3D12PipelineState> psoMesh3DOutline_;
    ComPtr<ID3D12PipelineState> psoMesh3DToon_;
    ComPtr<ID3D12PipelineState> psoMesh3DToonDoubleSided_;
    ComPtr<ID3D12PipelineState> psoDogSdf3D_;

    std::unordered_map<uint64_t, CachedTex> textures_;
    std::unordered_map<uint64_t, CachedMesh3D> meshes3D_;
    CachedTex meshTarget_;
    ComPtr<ID3D12Resource> meshDepth_;
    ComPtr<ID3D12DescriptorHeap> meshRtvHeap_, meshDsvHeap_;
    uint32_t whiteTexSlot_ = 0;
    uint64_t nextPrivateTexKey_ = kPrivateTexKeyBase + 1ULL;
    std::string adapterName_;
    bool available_ = false;
    bool deviceLost_ = false;
    bool dogSdf3DCompileFailed_ = false;
};

} // namespace ac::gpu::d3d12_detail

#endif // _WIN32
