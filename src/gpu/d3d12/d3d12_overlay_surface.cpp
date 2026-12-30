#ifdef _WIN32

#include "d3d12_device.h"
#include <algorithm>

namespace ac::gpu::d3d12_detail {

namespace {

class D3D12OverlaySurface final : public IGpuOverlaySurface {
public:
    D3D12OverlaySurface(D3D12GpuDevice& dev, HINSTANCE inst, const wchar_t* className, bool releaseOnHide)
        : dev_(dev), inst_(inst), className_(className), releaseOnHide_(releaseOnHide) {
        canvasTexKey_ = dev_.allocPrivateTexKey();
    }

    ~D3D12OverlaySurface() override {
        releaseSurface();
        if (hwnd_) {
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
    }

    bool init() {
        // WS_EX_LAYERED is required alongside WS_EX_TRANSPARENT on Windows for global
        // cross-process click-through; combined with WS_EX_NOREDIRECTIONBITMAP (and
        // never calling UpdateLayeredWindow/SetLayeredWindowAttributes), DirectComposition
        // renders with zero GDI redirection bitmap while passing 100% of clicks through.
        DWORD exStyle = WS_EX_LAYERED | WS_EX_NOREDIRECTIONBITMAP | WS_EX_TRANSPARENT |
                        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        hwnd_ = CreateWindowExW(exStyle, className_, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst_, nullptr);
        if (!hwnd_) return false;
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kFrameCount, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        if (FAILED(dev_.device()->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtvHeap_)))) return false;
        rtvInc_ = dev_.device()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        return true;
    }

    bool presentScene(const GpuFrameScene& scene, int screenX, int screenY, bool pixelsDirty) override {
        if (!hwnd_ || !dev_.isAvailable() || scene.widthPx <= 0 || scene.heightPx <= 0) return false;
        const bool sizeChanged = (!swapChain_ || width_ != scene.widthPx || height_ != scene.heightPx);
        if (!sizeChanged && visible_ && !pixelsDirty && scene.globalAlpha == lastAlpha_) {
            moveIfNeeded(screenX, screenY, false);
            return true;
        }
        if (scene.hasDogSdf3D && !dev_.ensureDogSdf3DPipeline()) return false;
        if (!ensureSwapChain(scene.widthPx, scene.heightPx)) return false;

        const UINT bb = swapChain_->GetCurrentBackBufferIndex();
        dev_.waitForFence(backBufferFence_[bb]);
        if (dev_.isDeviceLost()) return false;

        ID3D12Resource* rt = backBuffers_[bb].Get();
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        rtv.ptr += static_cast<SIZE_T>(bb) * rtvInc_;

        const D3D12_CPU_DESCRIPTOR_HANDLE* dsvPtr = nullptr;
        D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
        if (!scene.meshes3D.empty()) {
            if (!dev_.createOrResizeDepthBuffer(width_, height_, depthBuf_, dsvHeap_, depthW_, depthH_)) {
                return false;
            }
            dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
            dsvPtr = &dsv;
        }

        ID3D12GraphicsCommandList* cmd = nullptr;
        if (!dev_.beginFrame(cmd)) return false;
        dev_.transition(cmd, rt, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        dev_.recordSceneDraws(cmd, rtv, dsvPtr, scene);
        dev_.transition(cmd, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        const uint64_t sig = dev_.submitFrame(false);
        if (sig == 0) return false;
        backBufferFence_[bb] = sig;

        moveIfNeeded(screenX, screenY, sizeChanged || !visible_);
        return commitPresent(scene.globalAlpha);
    }

    bool presentCanvas(const Canvas2D& canvas, int screenX, int screenY,
                       uint8_t globalAlpha, bool pixelsDirty) override {
        if (!hwnd_ || !dev_.isAvailable() || canvas.width() <= 0 || canvas.height() <= 0) return false;
        const bool sizeChanged = (!swapChain_ || width_ != canvas.width() || height_ != canvas.height());
        if (!sizeChanged && visible_ && !pixelsDirty && globalAlpha == lastAlpha_) {
            moveIfNeeded(screenX, screenY, false);
            return true;
        }
        if (!ensureSwapChain(canvas.width(), canvas.height())) return false;

        const UINT bb = swapChain_->GetCurrentBackBufferIndex();
        dev_.waitForFence(backBufferFence_[bb]);
        if (dev_.isDeviceLost()) return false;

        ID3D12Resource* rt = backBuffers_[bb].Get();
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        rtv.ptr += static_cast<SIZE_T>(bb) * rtvInc_;

        ID3D12GraphicsCommandList* cmd = nullptr;
        if (!dev_.beginFrame(cmd)) return false;
        CachedTex* tex = dev_.ensureTexture(canvasTexKey_, canvas.width(), canvas.height(),
                                            DXGI_FORMAT_B8G8R8A8_UNORM, canvas.data(),
                                            static_cast<size_t>(canvas.width()) * 4,
                                            pixelsDirty || sizeChanged, cmd);
        if (!tex) {
            dev_.submitFrame(false);
            return false;
        }
        dev_.transition(cmd, rt, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        dev_.recordCanvasBlit(cmd, rtv, width_, height_, *tex, static_cast<float>(globalAlpha) * (1.0f / 255.0f));
        dev_.transition(cmd, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        const uint64_t sig = dev_.submitFrame(false);
        if (sig == 0) return false;
        backBufferFence_[bb] = sig;

        moveIfNeeded(screenX, screenY, sizeChanged || !visible_);
        return commitPresent(globalAlpha);
    }

    void hide() override {
        if (hwnd_ && visible_) {
            ShowWindow(hwnd_, SW_HIDE);
            visible_ = false;
        }
        if (releaseOnHide_) {
            releaseSurface();
        }
    }

    void ensureTopmost() override {
        if (!hwnd_ || !visible_) return;
        HWND prev = GetWindow(hwnd_, GW_HWNDPREV);
        if (!prev) return;
        if ((GetWindowLongPtrW(prev, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0) return;
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }

    void releaseSurface() override {
        releaseSwapChain();
        dev_.releaseTexture(canvasTexKey_, true);
    }

    void* nativeHandle() const override { return hwnd_; }

private:
    void moveIfNeeded(int screenX, int screenY, bool forceTopmost) {
        if (forceTopmost) {
            SetWindowPos(hwnd_, HWND_TOPMOST, screenX, screenY, width_, height_, SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            lastX_ = screenX;
            lastY_ = screenY;
        } else if (screenX != lastX_ || screenY != lastY_) {
            SetWindowPos(hwnd_, nullptr, screenX, screenY, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            lastX_ = screenX;
            lastY_ = screenY;
        }
    }

    bool commitPresent(uint8_t globalAlpha) {
        const HRESULT hr = swapChain_->Present(0, 0);
        if (FAILED(hr)) {
            dev_.checkDeviceLost(hr);
            return false;
        }
        dev_.dcomp()->Commit();
        lastAlpha_ = globalAlpha;
        if (!visible_) {
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            visible_ = true;
        }
        return true;
    }

    void releaseSwapChain() {
        dev_.waitForGpuIdle();
        for (uint32_t i = 0; i < kFrameCount; ++i) {
            backBuffers_[i].Reset();
            backBufferFence_[i] = 0;
        }
        dcompVisual_.Reset();
        dcompTarget_.Reset();
        swapChain_.Reset();
        depthBuf_.Reset();
        depthW_ = 0;
        depthH_ = 0;
        width_ = 0;
        height_ = 0;
    }

    bool ensureSwapChain(int w, int h) {
        w = std::max(1, w);
        h = std::max(1, h);
        if (swapChain_ && w == width_ && h == height_) return true;

        dev_.waitForGpuIdle();
        for (uint32_t i = 0; i < kFrameCount; ++i) {
            backBuffers_[i].Reset();
            backBufferFence_[i] = 0;
        }
        if (swapChain_) {
            const HRESULT hr = swapChain_->ResizeBuffers(kFrameCount, static_cast<UINT>(w), static_cast<UINT>(h),
                                                         DXGI_FORMAT_B8G8R8A8_UNORM, 0);
            if (FAILED(hr)) {
                if (dev_.checkDeviceLost(hr)) return false;
                releaseSwapChain();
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
            sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
            ComPtr<IDXGISwapChain1> sc1;
            const HRESULT hr = dev_.factory()->CreateSwapChainForComposition(dev_.queue(), &sd, nullptr, &sc1);
            if (FAILED(hr)) {
                dev_.checkDeviceLost(hr);
                return false;
            }
            if (FAILED(sc1.As(&swapChain_)) ||
                FAILED(dev_.dcomp()->CreateTargetForHwnd(hwnd_, TRUE, &dcompTarget_)) ||
                FAILED(dev_.dcomp()->CreateVisual(&dcompVisual_)) ||
                FAILED(dcompVisual_->SetContent(swapChain_.Get())) ||
                FAILED(dcompTarget_->SetRoot(dcompVisual_.Get()))) {
                releaseSwapChain();
                return false;
            }
        }

        D3D12_CPU_DESCRIPTOR_HANDLE hRtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        for (uint32_t i = 0; i < kFrameCount; ++i) {
            if (FAILED(swapChain_->GetBuffer(i, IID_PPV_ARGS(&backBuffers_[i])))) {
                releaseSwapChain();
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
    HINSTANCE inst_ = nullptr;
    const wchar_t* className_ = nullptr;
    bool releaseOnHide_ = false;
    HWND hwnd_ = nullptr;
    ComPtr<IDXGISwapChain3> swapChain_;
    ComPtr<IDCompositionTarget> dcompTarget_;
    ComPtr<IDCompositionVisual> dcompVisual_;
    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    ComPtr<ID3D12DescriptorHeap> dsvHeap_;
    ComPtr<ID3D12Resource> depthBuf_;
    ComPtr<ID3D12Resource> backBuffers_[kFrameCount];
    uint64_t backBufferFence_[kFrameCount]{};
    uint32_t rtvInc_ = 0;
    int depthW_ = 0;
    int depthH_ = 0;
    int width_ = 0;
    int height_ = 0;
    int lastX_ = 0;
    int lastY_ = 0;
    uint8_t lastAlpha_ = 255;
    bool visible_ = false;
    uint64_t canvasTexKey_ = 0;
};

} // namespace

std::unique_ptr<IGpuOverlaySurface> D3D12GpuDevice::createOverlaySurface(
    void* nativeInstance, const wchar_t* className, bool releaseOnHide) {
    if (!isAvailable()) return nullptr;
    auto s = std::make_unique<D3D12OverlaySurface>(*this, static_cast<HINSTANCE>(nativeInstance), className, releaseOnHide);
    if (!s->init()) return nullptr;
    return s;
}

} // namespace ac::gpu::d3d12_detail

#endif // _WIN32
