#ifdef _WIN32

#include "d3d12_device.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>

namespace ac::gpu::d3d12_detail {

namespace {

class D3D12UiSurface final : public IGpuUiSurface {
public:
    D3D12UiSurface(D3D12GpuDevice& dev, HWND hwnd)
        : dev_(dev), hwnd_(hwnd) {
        previewKey_ = dev_.allocPrivateTexKey();
    }

    ~D3D12UiSurface() override {
        releaseSurface();
    }

    void resize(int w, int h) override {
        targetW_ = std::max(1, w);
        targetH_ = std::max(1, h);
    }

    void releaseSurface() override {
        dev_.waitForGpuIdle();
        for (uint32_t i = 0; i < kFrameCount; ++i) {
            backBuffers_[i].Reset();
            backBufferFence_[i] = 0;
        }
        swapChain_.Reset();
        rtvHeap_.Reset();
        for (uint64_t k : ownedTexKeys_) {
            dev_.releaseTexture(k, true);
        }
        ownedTexKeys_.clear();
        dev_.releaseTexture(previewKey_, true);
        lastPreviewRevision_ = 0;
        width_ = height_ = 0;
    }

    bool renderImGui(ImDrawData* drawData, const Canvas2D* previewCanvas,
                     uint64_t previewTexId, uint32_t clearColorBgra,
                     uint64_t previewRevision) override {
        if (!drawData || !hwnd_ || !dev_.isAvailable()) return false;
        const int scaledW = static_cast<int>(std::ceil(drawData->DisplaySize.x * drawData->FramebufferScale.x));
        const int scaledH = static_cast<int>(std::ceil(drawData->DisplaySize.y * drawData->FramebufferScale.y));
        const int fbW = std::max(1, targetW_ > 0 ? targetW_ : scaledW);
        const int fbH = std::max(1, targetH_ > 0 ? targetH_ : scaledH);
        if (!ensureSwapChain(fbW, fbH)) return false;

        const UINT bb = swapChain_->GetCurrentBackBufferIndex();
        dev_.waitForFence(backBufferFence_[bb]);
        if (dev_.isDeviceLost()) return false;

        ID3D12Resource* rt = backBuffers_[bb].Get();
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        rtv.ptr += static_cast<SIZE_T>(bb) * rtvInc_;

        ID3D12GraphicsCommandList* cmd = nullptr;
        if (!dev_.beginFrame(cmd)) return false;

        dev_.transition(cmd, rt, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        ImGuiDrawParams params{};
        params.cmd = cmd;
        params.rtv = rtv;
        params.width = width_;
        params.height = height_;
        params.drawData = drawData;
        params.previewCanvas = previewCanvas;
        params.previewTexId = previewTexId;
        params.previewTexKey = previewKey_;
        params.previewRevision = previewRevision;
        params.lastPreviewRevision = &lastPreviewRevision_;
        params.ownedTexKeys = &ownedTexKeys_;
        params.clearColorBgra = clearColorBgra;

        const bool ok = dev_.recordImGuiDraws(params);
        dev_.transition(cmd, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        const uint64_t sig = dev_.submitFrame(false);
        if (!ok || sig == 0) return false;
        backBufferFence_[bb] = sig;

        const HRESULT hr = swapChain_->Present(0, 0);
        if (FAILED(hr)) {
            dev_.checkDeviceLost(hr);
            return false;
        }
        return true;
    }

private:
    bool ensureSwapChain(int w, int h) {
        w = std::max(1, w);
        h = std::max(1, h);
        if (swapChain_ && w == width_ && h == height_) return true;

        dev_.waitForGpuIdle();
        for (uint32_t i = 0; i < kFrameCount; ++i) {
            backBuffers_[i].Reset();
            backBufferFence_[i] = 0;
        }
        if (!rtvHeap_) {
            D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kFrameCount, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
            if (FAILED(dev_.device()->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtvHeap_)))) return false;
            rtvInc_ = dev_.device()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        }
        if (swapChain_) {
            const HRESULT hr = swapChain_->ResizeBuffers(kFrameCount, static_cast<UINT>(w), static_cast<UINT>(h),
                                                         DXGI_FORMAT_B8G8R8A8_UNORM, 0);
            if (FAILED(hr)) {
                if (dev_.checkDeviceLost(hr)) return false;
                swapChain_.Reset();
            }
        }
        if (!swapChain_) {
            DXGI_SWAP_CHAIN_DESC1 sd{};
            sd.Width = static_cast<UINT>(w);
            sd.Height = static_cast<UINT>(h);
            sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            sd.SampleDesc.Count = 1;
            sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sd.BufferCount = kFrameCount;
            sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            ComPtr<IDXGISwapChain1> sc1;
            const HRESULT hr = dev_.factory()->CreateSwapChainForHwnd(dev_.queue(), hwnd_, &sd, nullptr, nullptr, &sc1);
            if (FAILED(hr)) {
                dev_.checkDeviceLost(hr);
                return false;
            }
            dev_.factory()->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
            if (FAILED(sc1.As(&swapChain_))) {
                releaseSurface();
                return false;
            }
        }

        D3D12_CPU_DESCRIPTOR_HANDLE hRtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        for (uint32_t i = 0; i < kFrameCount; ++i) {
            if (FAILED(swapChain_->GetBuffer(i, IID_PPV_ARGS(&backBuffers_[i])))) {
                releaseSurface();
                return false;
            }
            dev_.device()->CreateRenderTargetView(backBuffers_[i].Get(), nullptr, hRtv);
            hRtv.ptr += rtvInc_;
        }
        width_ = w;
        height_ = h;
        return true;
    }

    D3D12GpuDevice& dev_;
    HWND hwnd_ = nullptr;
    ComPtr<IDXGISwapChain3> swapChain_;
    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    ComPtr<ID3D12Resource> backBuffers_[kFrameCount];
    uint64_t backBufferFence_[kFrameCount]{};
    uint32_t rtvInc_ = 0;
    int width_ = 0;
    int height_ = 0;
    int targetW_ = 860;
    int targetH_ = 840;
    std::unordered_set<uint64_t> ownedTexKeys_;
    uint64_t previewKey_ = 0;
    uint64_t lastPreviewRevision_ = 0;
};

} // namespace

std::unique_ptr<IGpuUiSurface> D3D12GpuDevice::createUiSurface(void* nativeHwnd) {
    if (!isAvailable() || !nativeHwnd) return nullptr;
    return std::make_unique<D3D12UiSurface>(*this, static_cast<HWND>(nativeHwnd));
}

} // namespace ac::gpu::d3d12_detail

#endif // _WIN32
