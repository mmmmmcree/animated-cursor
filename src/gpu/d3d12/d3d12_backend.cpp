#include "d3d12_backend.h"

#ifdef _WIN32

#include "core/math_utils.h"
#include "imgui.h"
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dcomp.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace ac::gpu {

namespace {

using Microsoft::WRL::ComPtr;

constexpr uint32_t kMaxSrvDescriptors = 256;
constexpr uint64_t kUploadHeapBytes = 4u * 1024u * 1024u; // 4 MB persistent ring buffer (covers ImGui font + sprites)
constexpr uint32_t kFrameCount = 2;

inline size_t alignUp(size_t val, size_t align) {
    return (val + align - 1u) & ~(align - 1u);
}

// ---------- Dynamic DLL Loader (zero hard .lib dependencies) ----------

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

    bool load() {
        d3d12 = LoadLibraryW(L"d3d12.dll");
        dxgi = LoadLibraryW(L"dxgi.dll");
        dcomp = LoadLibraryW(L"dcomp.dll");
        d3dcompiler = LoadLibraryW(L"d3dcompiler_47.dll");
        if (!d3d12 || !dxgi || !dcomp || !d3dcompiler) return false;
        createDevice = reinterpret_cast<FnD3D12CreateDevice>(GetProcAddress(d3d12, "D3D12CreateDevice"));
        createFactory = reinterpret_cast<FnCreateDXGIFactory1>(GetProcAddress(dxgi, "CreateDXGIFactory1"));
        createDComp = reinterpret_cast<FnDCompositionCreateDevice>(GetProcAddress(dcomp, "DCompositionCreateDevice"));
        compile = reinterpret_cast<FnD3DCompile>(GetProcAddress(d3dcompiler, "D3DCompile"));
        return createDevice && createFactory && createDComp && compile;
    }

    ~GpuDlls() {
        if (d3dcompiler) FreeLibrary(d3dcompiler);
        if (dcomp) FreeLibrary(dcomp);
        if (dxgi) FreeLibrary(dxgi);
        if (d3d12) FreeLibrary(d3d12);
    }
};

// ---------- Shared Constant Buffer Layouts (256-byte aligned in upload heap) ----------

struct alignas(16) ShadowCb {
    float viewW, viewH, centerX, centerY;
    float invRx, invRy, r, g;
    float b, a, globalAlpha, pad;
};

struct alignas(16) ParticleCb {
    float viewW, viewH, centerX, centerY;
    float radius, rotCos, rotSin, shape; // 0=smoke, 1=sparkle4, 2=ring, 3=circle
    float r, g, b, a;
    float globalAlpha, pad0, pad1, pad2;
};

struct alignas(16) VolumetricCb {
    float invA, invB, invC, invD;
    float invTx, invTy, dstLeft, dstTop;
    float invDstW, invDstH, dstW, dstH;
    float centerLocalX, srcW, srcH, alpha;
    float desaturate, sharpBilinear, sharpPxX, sharpPxY;
    float headYawRad, bodyYawRad, headPitchRad, bodyPitchRad;
    float neckV, parallaxStrength, shadeStrength, rimStrength;
    float groundAo, flipSignX, rimR, rimG;
    float rimB, useRowWarp, globalAlpha, viewW;
    float viewH, pad0, pad1, pad2;
    float rowWarps[32][4]; // x=dxLocal, y=invScaleX
};

struct alignas(16) BlitUiCb {
    float scaleX, scaleY, offsetX, offsetY;
    float mode, globalAlpha, pad0, pad1; // 0=straight RGBA, 1=Alpha8, 2=premultiplied BGRA
};

// ---------- Compact HLSL SM 5.0 Shaders ----------

const char* kFullscreenVs = R"(
struct VSOut {
    float4 pos : SV_POSITION;
    float2 px  : TEXCOORD0;
};
cbuffer ViewCB : register(b0) {
    float4 viewInfo;
};
VSOut main(uint id : SV_VertexID) {
    float2 uv = float2((id << 1) & 2, id & 2);
    VSOut o;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    o.px = float2(uv.x * viewInfo.x, uv.y * viewInfo.y);
    return o;
}
)";

const char* kShadowPs = R"(
cbuffer ShadowCB : register(b0) {
    float4 c0; // viewW, viewH, centerX, centerY
    float4 c1; // invRx, invRy, r, g
    float4 c2; // b, a, globalAlpha, pad
};
struct PSIn {
    float4 pos : SV_POSITION;
    float2 px  : TEXCOORD0;
};
float4 main(PSIn i) : SV_TARGET {
    float2 n = float2((i.pos.x - c0.z) * c1.x, (i.pos.y - c0.w) * c1.y);
    float r2 = dot(n, n);
    if (r2 >= 1.0) discard;
    float fall = 1.0 - r2;
    float a = c2.y * fall * fall * c2.z;
    if (a <= 0.002) discard;
    return float4(c1.z * a, c1.w * a, c2.x * a, a);
}
)";

const char* kParticlePs = R"(
cbuffer ParticleCB : register(b0) {
    float4 c0; // viewW, viewH, centerX, centerY
    float4 c1; // radius, rotCos, rotSin, shape
    float4 c2; // r, g, b, a
    float4 c3; // globalAlpha, pad...
};
struct PSIn {
    float4 pos : SV_POSITION;
    float2 px  : TEXCOORD0;
};
float4 main(PSIn i) : SV_TARGET {
    float2 d = i.pos.xy - c0.zw;
    float2 r = float2(d.x * c1.y + d.y * c1.z, -d.x * c1.z + d.y * c1.y);
    float rad = max(1.0, c1.x);
    float shape = c1.w;
    float cov = 0.0;
    if (shape < 0.5) {
        float dist = length(r) / rad;
        if (dist >= 1.0) discard;
        float f = 1.0 - dist * dist;
        cov = f * f;
    } else if (shape < 1.5) {
        float2 ar = abs(r) / rad;
        float star = pow(max(0.0, ar.x), 0.45) + pow(max(0.0, ar.y), 0.45);
        cov = saturate((1.0 - star) * 3.5);
    } else if (shape < 2.5) {
        float dist = abs(length(r) - rad);
        cov = saturate(1.5 - dist);
    } else {
        float dist = length(r) - rad;
        cov = saturate(0.5 - dist);
    }
    float a = c2.w * cov * c3.x;
    if (a <= 0.002) discard;
    return float4(c2.x * a, c2.y * a, c2.z * a, a);
}
)";

const char* kVolumetricVs = R"(
cbuffer VolCB : register(b0) {
    float4 v0; float4 v1; float4 v2; float4 v3;
    float4 v4; float4 v5; float4 v6; float4 v7;
    float4 v8; float4 v9;
    float4 rowWarps[32];
};
struct VSOut {
    float4 pos : SV_POSITION;
};
VSOut main(uint id : SV_VertexID) {
    float2 uv = float2((id << 1) & 2, id & 2);
    VSOut o;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}
)";

const char* kVolumetricPs = R"(
cbuffer VolCB : register(b0) {
    float4 v0; // invA, invB, invC, invD
    float4 v1; // invTx, invTy, dstLeft, dstTop
    float4 v2; // invDstW, invDstH, dstW, dstH
    float4 v3; // centerLocalX, srcW, srcH, alpha
    float4 v4; // desaturate, sharpBilinear, sharpPxX, sharpPxY
    float4 v5; // headYawRad, bodyYawRad, headPitchRad, bodyPitchRad
    float4 v6; // neckV, parallaxStrength, shadeStrength, rimStrength
    float4 v7; // groundAo, flipSignX, rimR, rimG
    float4 v8; // rimB, useRowWarp, globalAlpha, viewW
    float4 v9; // viewH, pad...
    float4 rowWarps[32]; // x=dxLocal, y=invScaleX
};
Texture2D<float4> gColor : register(t0);
Texture2D<float4> gSurf  : register(t1);
SamplerState gLinear : register(s0);
SamplerState gPoint  : register(s1);

float3 invRotLight(float3 l, float cosY, float sinY, float cosP, float sinP, float flipX) {
    float tx = l.x * cosY - l.z * sinY;
    float tz = l.x * sinY + l.z * cosY;
    float oy = l.y * cosP + tz * sinP;
    float oz = -l.y * sinP + tz * cosP;
    return float3(tx * flipX, oy, oz);
}

float4 main(float4 svPos : SV_POSITION) : SV_TARGET {
    float2 lp = float2(v0.x * svPos.x + v0.z * svPos.y + v1.x,
                       v0.y * svPos.x + v0.w * svPos.y + v1.y);
    float u = (lp.x - v1.z) * v2.x;
    float v = (lp.y - v1.w) * v2.y;
    if (v < 0.0 || v >= 1.0) discard;

    float su = u;
    if (v8.y > 0.5) {
        int wi = clamp(int(v * 32.0), 0, 31);
        float2 rw = rowWarps[wi].xy;
        float lx = v1.z + u * v2.z - rw.x;
        su = ((v3.x + (lx - v3.x) * rw.y) - v1.z) * v2.x;
    }
    if (su < 0.0 || su >= 1.0) discard;

    float vRow = saturate(v);
    float headW = 1.0 - smoothstep(v6.x - 0.11, v6.x + 0.11, vRow);
    float footAnchor = 1.0 - smoothstep(0.84, 0.98, vRow);
    float rowYaw = clamp(lerp(v5.y, v5.x, headW) * footAnchor, -0.75, 0.75);
    float rowPitch = clamp(lerp(v5.w, v5.z, headW) * footAnchor, -0.45, 0.45);
    float cosY = cos(rowYaw);
    float sinY = sin(rowYaw);
    float cosP = cos(rowPitch);
    float sinP = sin(rowPitch);
    float flipX = (v7.y >= 0.0) ? 1.0 : -1.0;

    float rowPU = clamp(sinY * 0.185 * v6.y, -0.155, 0.155) * flipX;
    float rowPV = clamp(sinP * 0.115 * v6.y, -0.100, 0.100);

    float depth = gSurf.SampleLevel(gPoint, float2(su, v), 0).a;
    float sv = v;
    if (depth > 0.0) {
        su -= depth * rowPU;
        sv += depth * rowPV;
        if (su < 0.0 || su >= 1.0 || sv < 0.0 || sv >= 1.0) discard;
    }

    float2 sampleUv = float2(su, sv);
    if (v4.y > 0.5) {
        float2 sz = v3.yz;
        float2 p = sampleUv * sz - 0.5;
        float2 i0 = floor(p);
        float2 f = p - i0;
        f = clamp((f - 0.5) * v4.zw + 0.5, 0.0, 1.0);
        sampleUv = (i0 + f + 0.5) / sz;
    }

    float4 col = gColor.SampleLevel(gLinear, sampleUv, 0);
    if (col.a <= 0.002) discard;

    float3 surf = gSurf.SampleLevel(gPoint, float2(su, sv), 0).rgb;
    float3 N = float3(surf.r * 2.0 - 1.0, surf.g * 2.0 - 1.0, surf.b);
    float3 keyDir = normalize(float3(-0.46, -0.58, 0.67));
    float3 Lk = invRotLight(keyDir, cosY, sinY, cosP, sinP, flipX);
    float rimSide = clamp(rowYaw * 2.4, -1.0, 1.0);
    float3 rimDir = normalize(float3(0.55 * rimSide - 0.25, -0.52, 0.42));
    float3 Lr = invRotLight(rimDir, cosY, sinY, cosP, sinP, flipX);
    float3 V = invRotLight(float3(0.0, 0.0, 1.0), cosY, sinY, cosP, sinP, flipX);

    float rowAo = 1.0 - 0.055 * v7.x * smoothstep(0.88, 0.99, vRow);
    float ndotl = dot(N, Lk);
    float shadeDelta = clamp((ndotl - 0.44) * 0.26 * v6.z, -0.12, 0.13);
    float lightMul = clamp((1.0 + shadeDelta) * rowAo, 0.74, 1.23);

    float ndotv = saturate(dot(N, V));
    float fres = 1.0 - ndotv;
    float rimDot = dot(N, Lr);
    float rimTerm = (rimDot > 0.0) ? min(0.265, fres * fres * rimDot * 0.22 * v6.w) : 0.0;

    float3 rimCol = float3(v7.z, v7.w, v8.x);
    col.rgb = min(float3(col.a, col.a, col.a), col.rgb * lightMul + rimCol * (rimTerm * col.a));

    if (v4.x > 0.002) {
        float lum = dot(col.rgb, float3(0.30, 0.59, 0.11));
        float stone = min(col.a, lum * 0.85 + col.a * 0.12);
        col.rgb = lerp(col.rgb, float3(stone, stone, stone), saturate(v4.x));
    }

    float ea = saturate(v3.w) * saturate(v8.z);
    return col * ea;
}
)";

const char* kUiVs = R"(
cbuffer UiCB : register(b0) {
    float4 s; // scaleX, scaleY, offsetX, offsetY
    float4 m; // mode, globalAlpha, pad, pad
};
struct VSIn {
    float2 pos : POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};
struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};
VSOut main(VSIn i) {
    VSOut o;
    o.pos = float4(i.pos.x * s.x + s.z, i.pos.y * s.y + s.w, 0.0, 1.0);
    o.uv = i.uv;
    o.col = i.col;
    return o;
}
)";

const char* kUiPs = R"(
cbuffer UiCB : register(b0) {
    float4 s;
    float4 m; // mode: 0=straight RGBA, 1=Alpha8, 2=premultiplied BGRA
};
Texture2D<float4> gTex : register(t0);
SamplerState gLinear : register(s0);
struct PSIn {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};
float4 main(PSIn i) : SV_TARGET {
    float4 t = gTex.SampleLevel(gLinear, i.uv, 0);
    float4 c = i.col;
    if (m.x < 0.5) {
        float4 o = t * c;
        o.a *= m.y;
        o.rgb *= o.a;
        return o;
    } else if (m.x < 1.5) {
        float a = c.a * t.r * m.y;
        return float4(c.rgb * a, a);
    } else {
        float a = t.a * c.a * m.y;
        float3 rgb = t.rgb * c.rgb * (c.a * m.y);
        return float4(min(rgb, float3(a, a, a)), a);
    }
}
)";

struct CachedTex {
    ComPtr<ID3D12Resource> res;
    uint32_t srvSlot = 0;
    int width = 0;
    int height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM;
    uint64_t lastUsedFrame = 0;
};

class D3D12GpuDevice;

class D3D12OverlaySurface final : public IGpuOverlaySurface {
public:
    D3D12OverlaySurface(D3D12GpuDevice& dev, HINSTANCE inst, const wchar_t* className, bool releaseOnHide);
    ~D3D12OverlaySurface() override;

    bool init();
    bool presentScene(const GpuFrameScene& scene, int screenX, int screenY, bool pixelsDirty) override;
    bool presentCanvas(const Canvas2D& canvas, int screenX, int screenY,
                       uint8_t globalAlpha, bool pixelsDirty) override;
    void hide() override;
    void ensureTopmost() override;
    void releaseSurface() override;
    void* nativeHandle() const override { return hwnd_; }

private:
    bool ensureSwapChain(int w, int h);
    void releaseSwapChain();

    D3D12GpuDevice& dev_;
    HINSTANCE inst_ = nullptr;
    const wchar_t* className_ = nullptr;
    bool releaseOnHide_ = false;
    HWND hwnd_ = nullptr;
    ComPtr<IDXGISwapChain3> swapChain_;
    ComPtr<IDCompositionTarget> dcompTarget_;
    ComPtr<IDCompositionVisual> dcompVisual_;
    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    ComPtr<ID3D12Resource> backBuffers_[kFrameCount];
    uint32_t rtvInc_ = 0;
    int width_ = 0;
    int height_ = 0;
    int lastX_ = 0;
    int lastY_ = 0;
    uint8_t lastAlpha_ = 255;
    bool visible_ = false;
    uint64_t canvasTexKey_ = 0;
};

class D3D12UiSurface final : public IGpuUiSurface {
public:
    D3D12UiSurface(D3D12GpuDevice& dev, HWND hwnd);
    ~D3D12UiSurface() override;

    void resize(int w, int h) override;
    bool renderImGui(ImDrawData* drawData, const Canvas2D* previewCanvas,
                     uint64_t previewTexId, uint32_t clearColorBgra) override;
    void releaseSurface() override;

private:
    bool ensureSwapChain(int w, int h);
    void syncImGuiTextures(ImDrawData* drawData);

    D3D12GpuDevice& dev_;
    HWND hwnd_ = nullptr;
    ComPtr<IDXGISwapChain3> swapChain_;
    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    ComPtr<ID3D12Resource> backBuffers_[kFrameCount];
    uint32_t rtvInc_ = 0;
    int width_ = 0;
    int height_ = 0;
    int targetW_ = 860;
    int targetH_ = 840;
    std::vector<uint64_t> ownedTexKeys_;
    uint64_t previewKey_ = 0;
};

class D3D12GpuDevice final : public IGpuDevice {
public:
    ~D3D12GpuDevice() override;

    bool init();
    bool isAvailable() const override { return available_; }
    std::string backendName() const override { return "D3D12"; }

    std::unique_ptr<IGpuOverlaySurface> createOverlaySurface(
        void* nativeInstance, const wchar_t* className, bool releaseOnHide) override;
    std::unique_ptr<IGpuUiSurface> createUiSurface(void* nativeHwnd) override;

    void trimUnusedTextures() override;
    bool renderSceneToCanvasForTest(const GpuFrameScene& scene,
                                    Canvas2D& outCanvas,
                                    double* outGpuMs = nullptr) override;

    // Shared internals for overlay & UI surfaces
    ID3D12Device* device() const { return device_.Get(); }
    ID3D12CommandQueue* queue() const { return queue_.Get(); }
    IDXGIFactory4* factory() const { return factory_.Get(); }
    IDCompositionDevice* dcomp() const { return dcomp_.Get(); }
    ID3D12DescriptorHeap* srvHeap() const { return srvHeap_.Get(); }
    D3D12_GPU_DESCRIPTOR_HANDLE srvGpuHandle(uint32_t slot) const;
    D3D12_CPU_DESCRIPTOR_HANDLE srvCpuHandle(uint32_t slot) const;
    uint32_t allocSrvSlot();
    void freeSrvSlot(uint32_t slot);

    uint64_t frameCounter() const { return frameCounter_; }
    uint64_t allocPrivateTexKey() { return nextPrivateTexKey_++; }

    bool beginFrame(ID3D12GraphicsCommandList*& outCmd);
    void endFrameAndWait(bool waitNow);
    void waitForGpuIdle();

    void* allocUploadBytes(size_t bytes, size_t alignment, D3D12_GPU_VIRTUAL_ADDRESS& outGpuAddr, size_t& outOffset);
    CachedTex* ensureTexture(uint64_t key, int w, int h, DXGI_FORMAT fmt, const uint8_t* src,
                             size_t srcRowBytes, bool alwaysReupload, ID3D12GraphicsCommandList* cmd);
    void releaseTexture(uint64_t key);
    void recordSceneDraws(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                          const GpuFrameScene& scene);
    void recordCanvasBlit(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                          int viewW, int viewH, const CachedTex& tex, float globalAlpha);

    ID3D12RootSignature* rootSig() const { return rootSig_.Get(); }
    ID3D12PipelineState* psoShadow() const { return psoShadow_.Get(); }
    ID3D12PipelineState* psoParticle() const { return psoParticle_.Get(); }
    ID3D12PipelineState* psoVolumetric() const { return psoVolumetric_.Get(); }
    ID3D12PipelineState* psoUi() const { return psoUi_.Get(); }
    uint32_t whiteTexSlot() const { return whiteTexSlot_; }

private:
    bool compilePipelines();
    void transition(ID3D12GraphicsCommandList* cmd, ID3D12Resource* res,
                    D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);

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
    uint32_t frameIdx_ = 0;
    uint64_t frameCounter_ = 1;

    ComPtr<ID3D12DescriptorHeap> srvHeap_;
    uint32_t srvInc_ = 0;
    std::vector<uint32_t> freeSrvs_;

    ComPtr<ID3D12Resource> uploadBuf_;
    uint8_t* uploadPtr_ = nullptr;
    size_t uploadCursor_ = 0;

    ComPtr<ID3D12RootSignature> rootSig_;
    ComPtr<ID3D12PipelineState> psoShadow_;
    ComPtr<ID3D12PipelineState> psoParticle_;
    ComPtr<ID3D12PipelineState> psoVolumetric_;
    ComPtr<ID3D12PipelineState> psoUi_;

    std::unordered_map<uint64_t, CachedTex> textures_;
    uint32_t whiteTexSlot_ = 0;
    uint64_t nextPrivateTexKey_ = 0x4000000000000001ULL;
    bool available_ = false;
};

// ---------- D3D12GpuDevice Implementation ----------

D3D12GpuDevice::~D3D12GpuDevice() {
    if (available_) {
        waitForGpuIdle();
    }
    textures_.clear();
    if (uploadBuf_ && uploadPtr_) {
        uploadBuf_->Unmap(0, nullptr);
        uploadPtr_ = nullptr;
    }
    if (fenceEvent_) {
        CloseHandle(fenceEvent_);
        fenceEvent_ = nullptr;
    }
}

void D3D12GpuDevice::transition(ID3D12GraphicsCommandList* cmd, ID3D12Resource* res,
                                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    if (before == after || !res) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    cmd->ResourceBarrier(1, &b);
}

bool D3D12GpuDevice::init() {
    if (!dlls_.load()) return false;
    if (FAILED(dlls_.createFactory(IID_PPV_ARGS(&factory_)))) return false;

    // Pick first real hardware adapter (skip Microsoft WARP software rasterizer).
    ComPtr<IDXGIAdapter1> chosen;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> ad;
        if (factory_->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(ad->GetDesc1(&desc))) continue;
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        if (SUCCEEDED(dlls_.createDevice(ad.Get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr))) {
            chosen = ad;
            break;
        }
    }
    if (!chosen) return false;
    if (FAILED(dlls_.createDevice(chosen.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device_)))) return false;

    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(device_->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue_)))) return false;
    if (FAILED(dlls_.createDComp(nullptr, IID_PPV_ARGS(&dcomp_)))) return false;

    for (uint32_t i = 0; i < kFrameCount; ++i) {
        if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocs_[i])))) {
            return false;
        }
    }
    if (FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocs_[0].Get(), nullptr, IID_PPV_ARGS(&cmdList_)))) {
        return false;
    }
    cmdList_->Close();

    if (FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)))) return false;
    fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!fenceEvent_) return false;

    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = kMaxSrvDescriptors;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&srvHeap_)))) return false;
    srvInc_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    freeSrvs_.reserve(kMaxSrvDescriptors);
    for (int i = static_cast<int>(kMaxSrvDescriptors) - 1; i >= 0; --i) {
        freeSrvs_.push_back(static_cast<uint32_t>(i));
    }

    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = kUploadHeapBytes;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                IID_PPV_ARGS(&uploadBuf_)))) {
        return false;
    }
    D3D12_RANGE noRead{0, 0};
    if (FAILED(uploadBuf_->Map(0, &noRead, reinterpret_cast<void**>(&uploadPtr_)))) return false;

    if (!compilePipelines()) return false;

    // Seed slot 0 with a 1x1 solid white RGBA texture for untextured ImGui primitives.
    ID3D12GraphicsCommandList* cmd = nullptr;
    if (!beginFrame(cmd)) return false;
    const uint8_t whitePx[4] = {255, 255, 255, 255};
    CachedTex* wt = ensureTexture(0x00000000FFFFFFFFULL, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, whitePx, 4, true, cmd);
    if (!wt) {
        endFrameAndWait(true);
        return false;
    }
    whiteTexSlot_ = wt->srvSlot;
    endFrameAndWait(true);

    available_ = true;
    return true;
}

bool D3D12GpuDevice::compilePipelines() {
    D3D12_DESCRIPTOR_RANGE r0{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};
    D3D12_DESCRIPTOR_RANGE r1{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};

    D3D12_ROOT_PARAMETER params[3]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable = {1, &r0};
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[2].DescriptorTable = {1, &r1};
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC samplers[2]{};
    samplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samplers[0].AddressU = samplers[0].AddressV = samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[0].ShaderRegister = 0;
    samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    samplers[1].AddressU = samplers[1].AddressV = samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].ShaderRegister = 1;
    samplers[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rsd{};
    rsd.NumParameters = 3;
    rsd.pParameters = params;
    rsd.NumStaticSamplers = 2;
    rsd.pStaticSamplers = samplers;
    rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> sigBlob, errBlob;
    // D3D12SerializeRootSignature is inside d3d12.dll
    using FnSerSig = HRESULT(WINAPI*)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**);
    auto serSig = reinterpret_cast<FnSerSig>(GetProcAddress(dlls_.d3d12, "D3D12SerializeRootSignature"));
    if (!serSig) return false;
    if (FAILED(serSig(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob))) return false;
    if (FAILED(device_->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&rootSig_)))) {
        return false;
    }

    auto compile = [&](const char* src, const char* target) -> ComPtr<ID3DBlob> {
        ComPtr<ID3DBlob> blob, err;
        UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS;
        if (FAILED(dlls_.compile(src, std::strlen(src), nullptr, nullptr, nullptr, "main", target, flags, 0, &blob, &err))) {
            return nullptr;
        }
        return blob;
    };

    auto fsVs = compile(kFullscreenVs, "vs_5_0");
    auto shPs = compile(kShadowPs, "ps_5_0");
    auto ptPs = compile(kParticlePs, "ps_5_0");
    auto vlVs = compile(kVolumetricVs, "vs_5_0");
    auto vlPs = compile(kVolumetricPs, "ps_5_0");
    auto uiVs = compile(kUiVs, "vs_5_0");
    auto uiPs = compile(kUiPs, "ps_5_0");
    if (!fsVs || !shPs || !ptPs || !vlVs || !vlPs || !uiVs || !uiPs) return false;

    D3D12_BLEND_DESC blend{};
    blend.RenderTarget[0].BlendEnable = TRUE;
    blend.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
    blend.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blend.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
    blend.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    blend.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    blend.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blend.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    D3D12_RASTERIZER_DESC rast{};
    rast.FillMode = D3D12_FILL_MODE_SOLID;
    rast.CullMode = D3D12_CULL_MODE_NONE;
    rast.DepthClipEnable = FALSE;

    auto makePso = [&](ID3DBlob* vs, ID3DBlob* ps, const D3D12_INPUT_ELEMENT_DESC* elems, UINT numElems,
                       ComPtr<ID3D12PipelineState>& out) -> bool {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
        pd.pRootSignature = rootSig_.Get();
        pd.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        pd.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        pd.BlendState = blend;
        pd.SampleMask = UINT_MAX;
        pd.RasterizerState = rast;
        pd.InputLayout = {elems, numElems};
        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.NumRenderTargets = 1;
        pd.RTVFormats[0] = DXGI_FORMAT_B8G8R8A8_UNORM;
        pd.SampleDesc.Count = 1;
        return SUCCEEDED(device_->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&out)));
    };

    D3D12_INPUT_ELEMENT_DESC uiElems[3] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(ImDrawVert, pos)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(ImDrawVert, uv)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, static_cast<UINT>(offsetof(ImDrawVert, col)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
    };

    return makePso(fsVs.Get(), shPs.Get(), nullptr, 0, psoShadow_) &&
           makePso(fsVs.Get(), ptPs.Get(), nullptr, 0, psoParticle_) &&
           makePso(vlVs.Get(), vlPs.Get(), nullptr, 0, psoVolumetric_) &&
           makePso(uiVs.Get(), uiPs.Get(), uiElems, 3, psoUi_);
}

D3D12_GPU_DESCRIPTOR_HANDLE D3D12GpuDevice::srvGpuHandle(uint32_t slot) const {
    D3D12_GPU_DESCRIPTOR_HANDLE h = srvHeap_->GetGPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<UINT64>(slot) * srvInc_;
    return h;
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12GpuDevice::srvCpuHandle(uint32_t slot) const {
    D3D12_CPU_DESCRIPTOR_HANDLE h = srvHeap_->GetCPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<SIZE_T>(slot) * srvInc_;
    return h;
}

uint32_t D3D12GpuDevice::allocSrvSlot() {
    if (freeSrvs_.empty()) return kMaxSrvDescriptors;
    uint32_t s = freeSrvs_.back();
    freeSrvs_.pop_back();
    return s;
}

void D3D12GpuDevice::freeSrvSlot(uint32_t slot) {
    if (slot < kMaxSrvDescriptors) {
        freeSrvs_.push_back(slot);
    }
}

void D3D12GpuDevice::waitForGpuIdle() {
    if (!queue_ || !fence_ || !fenceEvent_) return;
    ++fenceValue_;
    if (SUCCEEDED(queue_->Signal(fence_.Get(), fenceValue_))) {
        if (fence_->GetCompletedValue() < fenceValue_) {
            fence_->SetEventOnCompletion(fenceValue_, fenceEvent_);
            WaitForSingleObject(fenceEvent_, 2000);
        }
    }
}

bool D3D12GpuDevice::beginFrame(ID3D12GraphicsCommandList*& outCmd) {
    ++frameCounter_;
    uint64_t waitVal = slotFence_[frameIdx_];
    if (waitVal > 0 && fence_->GetCompletedValue() < waitVal) {
        fence_->SetEventOnCompletion(waitVal, fenceEvent_);
        WaitForSingleObject(fenceEvent_, 2000);
    }
    if (FAILED(allocs_[frameIdx_]->Reset())) return false;
    if (FAILED(cmdList_->Reset(allocs_[frameIdx_].Get(), nullptr))) return false;
    uploadCursor_ = (frameIdx_ == 0) ? 0u : (kUploadHeapBytes / 2u);
    ID3D12DescriptorHeap* heaps[1] = {srvHeap_.Get()};
    cmdList_->SetDescriptorHeaps(1, heaps);
    cmdList_->SetGraphicsRootSignature(rootSig_.Get());
    outCmd = cmdList_.Get();
    return true;
}

void D3D12GpuDevice::endFrameAndWait(bool waitNow) {
    cmdList_->Close();
    ID3D12CommandList* lists[1] = {cmdList_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    ++fenceValue_;
    queue_->Signal(fence_.Get(), fenceValue_);
    slotFence_[frameIdx_] = fenceValue_;
    if (waitNow && fence_->GetCompletedValue() < fenceValue_) {
        fence_->SetEventOnCompletion(fenceValue_, fenceEvent_);
        WaitForSingleObject(fenceEvent_, 2000);
    }
    frameIdx_ = (frameIdx_ + 1u) % kFrameCount;
}

void* D3D12GpuDevice::allocUploadBytes(size_t bytes, size_t alignment,
                                       D3D12_GPU_VIRTUAL_ADDRESS& outGpuAddr, size_t& outOffset) {
    size_t halfStart = (frameIdx_ == 0) ? 0u : (kUploadHeapBytes / 2u);
    size_t halfEnd = halfStart + (kUploadHeapBytes / 2u);
    size_t aligned = alignUp(uploadCursor_, alignment);
    if (aligned + bytes > halfEnd) {
        return nullptr;
    }
    uploadCursor_ = aligned + bytes;
    outOffset = aligned;
    outGpuAddr = uploadBuf_->GetGPUVirtualAddress() + aligned;
    return uploadPtr_ + aligned;
}

CachedTex* D3D12GpuDevice::ensureTexture(uint64_t key, int w, int h, DXGI_FORMAT fmt,
                                         const uint8_t* src, size_t srcRowBytes,
                                         bool alwaysReupload, ID3D12GraphicsCommandList* cmd) {
    if (w <= 0 || h <= 0) return nullptr;
    auto it = textures_.find(key);
    bool needCreate = (it == textures_.end() || it->second.width != w || it->second.height != h || it->second.format != fmt);
    if (!needCreate && !alwaysReupload) {
        it->second.lastUsedFrame = frameCounter_;
        return &it->second;
    }
    if (!src) return nullptr;

    if (needCreate) {
        if (it != textures_.end()) {
            freeSrvSlot(it->second.srvSlot);
            textures_.erase(it);
        }
        uint32_t slot = allocSrvSlot();
        if (slot >= kMaxSrvDescriptors) {
            trimUnusedTextures();
            slot = allocSrvSlot();
            if (slot >= kMaxSrvDescriptors) return nullptr;
        }
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        rd.Width = static_cast<UINT64>(w);
        rd.Height = static_cast<UINT>(h);
        rd.DepthOrArraySize = 1;
        rd.MipLevels = 1;
        rd.Format = fmt;
        rd.SampleDesc.Count = 1;
        ComPtr<ID3D12Resource> tex;
        if (FAILED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                    IID_PPV_ARGS(&tex)))) {
            freeSrvSlot(slot);
            return nullptr;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC svd{};
        svd.Format = fmt;
        svd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        svd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        svd.Texture2D.MipLevels = 1;
        device_->CreateShaderResourceView(tex.Get(), &svd, srvCpuHandle(slot));

        CachedTex ct{};
        ct.res = std::move(tex);
        ct.srvSlot = slot;
        ct.width = w;
        ct.height = h;
        ct.format = fmt;
        ct.lastUsedFrame = frameCounter_;
        it = textures_.emplace(key, std::move(ct)).first;
    } else {
        transition(cmd, it->second.res.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        it->second.lastUsedFrame = frameCounter_;
    }

    size_t dstPitch = alignUp(srcRowBytes, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
    size_t totalBytes = dstPitch * static_cast<size_t>(h);
    D3D12_GPU_VIRTUAL_ADDRESS gpuAddr = 0;
    size_t offset = 0;
    uint8_t* dst = static_cast<uint8_t*>(allocUploadBytes(totalBytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT, gpuAddr, offset));
    if (!dst) {
        transition(cmd, it->second.res.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        return &it->second;
    }
    for (int y = 0; y < h; ++y) {
        std::memcpy(dst + static_cast<size_t>(y) * dstPitch, src + static_cast<size_t>(y) * srcRowBytes, srcRowBytes);
    }

    D3D12_TEXTURE_COPY_LOCATION srcLoc{};
    srcLoc.pResource = uploadBuf_.Get();
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    srcLoc.PlacedFootprint.Offset = offset;
    srcLoc.PlacedFootprint.Footprint.Format = fmt;
    srcLoc.PlacedFootprint.Footprint.Width = static_cast<UINT>(w);
    srcLoc.PlacedFootprint.Footprint.Height = static_cast<UINT>(h);
    srcLoc.PlacedFootprint.Footprint.Depth = 1;
    srcLoc.PlacedFootprint.Footprint.RowPitch = static_cast<UINT>(dstPitch);

    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = it->second.res.Get();
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dstLoc.SubresourceIndex = 0;

    cmd->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
    transition(cmd, it->second.res.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    return &it->second;
}

void D3D12GpuDevice::releaseTexture(uint64_t key) {
    auto it = textures_.find(key);
    if (it == textures_.end()) return;
    freeSrvSlot(it->second.srvSlot);
    textures_.erase(it);
}

void D3D12GpuDevice::trimUnusedTextures() {
    waitForGpuIdle();
    for (auto it = textures_.begin(); it != textures_.end(); ) {
        bool keep = (it->first == 0x00000000FFFFFFFFULL) ||
                    (it->first >= 0x4000000000000000ULL) ||
                    (frameCounter_ - it->second.lastUsedFrame < 4);
        if (!keep) {
            freeSrvSlot(it->second.srvSlot);
            it = textures_.erase(it);
        } else {
            ++it;
        }
    }
}

void D3D12GpuDevice::recordSceneDraws(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                                      const GpuFrameScene& scene) {
    const float w = static_cast<float>(std::max(1, scene.widthPx));
    const float h = static_cast<float>(std::max(1, scene.heightPx));
    const float gAlpha = static_cast<float>(scene.globalAlpha) * (1.0f / 255.0f);

    D3D12_VIEWPORT vp{0.0f, 0.0f, w, h, 0.0f, 1.0f};
    D3D12_RECT scissor{0, 0, scene.widthPx, scene.heightPx};
    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    cmd->RSSetViewports(1, &vp);
    cmd->RSSetScissorRects(1, &scissor);
    const float clearColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    cmd->ClearRenderTargetView(rtv, clearColor, 0, nullptr);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // 1. Soft shadows
    cmd->SetPipelineState(psoShadow_.Get());
    for (const auto& sh : scene.shadows) {
        if (sh.rx <= 0.5f || sh.ry <= 0.5f || sh.a <= 0.002f) continue;
        D3D12_GPU_VIRTUAL_ADDRESS addr = 0;
        size_t off = 0;
        auto* cb = static_cast<ShadowCb*>(allocUploadBytes(sizeof(ShadowCb), 256, addr, off));
        if (!cb) break;
        *cb = ShadowCb{w, h, sh.centerX, sh.centerY, 1.0f / sh.rx, 1.0f / sh.ry, sh.r, sh.g, sh.b, sh.a, gAlpha, 0.0f};
        cmd->SetGraphicsRootConstantBufferView(0, addr);
        cmd->DrawInstanced(3, 1, 0, 0);
    }

    // 2. Volumetric sprites
    cmd->SetPipelineState(psoVolumetric_.Get());
    for (const auto& sp : scene.sprites) {
        if (!sp.colorPbgra || !sp.surfaceRgba || sp.colorW <= 0 || sp.colorH <= 0) continue;
        Mat2D m{sp.matA, sp.matB, sp.matC, sp.matD, sp.matTx, sp.matTy};
        Mat2D inv{};
        if (!m.invert(inv)) continue;
        CachedTex* cTex = ensureTexture(sp.colorTexId, sp.colorW, sp.colorH, DXGI_FORMAT_B8G8R8A8_UNORM,
                                        sp.colorPbgra, static_cast<size_t>(sp.colorW) * 4, false, cmd);
        CachedTex* sTex = ensureTexture(sp.surfaceTexId, sp.surfaceDim, sp.surfaceDim, DXGI_FORMAT_R8G8B8A8_UNORM,
                                        sp.surfaceRgba, static_cast<size_t>(sp.surfaceDim) * 4, false, cmd);
        if (!cTex || !sTex) continue;

        D3D12_GPU_VIRTUAL_ADDRESS addr = 0;
        size_t off = 0;
        auto* cb = static_cast<VolumetricCb*>(allocUploadBytes(sizeof(VolumetricCb), 256, addr, off));
        if (!cb) break;
        std::memset(cb, 0, sizeof(*cb));
        cb->invA = inv.a; cb->invB = inv.b; cb->invC = inv.c; cb->invD = inv.d;
        cb->invTx = inv.tx; cb->invTy = inv.ty;
        cb->dstLeft = sp.dstLeft; cb->dstTop = sp.dstTop;
        cb->dstW = std::max(1e-3f, sp.dstRight - sp.dstLeft);
        cb->dstH = std::max(1e-3f, sp.dstBottom - sp.dstTop);
        cb->invDstW = 1.0f / cb->dstW;
        cb->invDstH = 1.0f / cb->dstH;
        cb->centerLocalX = (sp.dstLeft + sp.dstRight) * 0.5f;
        cb->srcW = static_cast<float>(sp.colorW);
        cb->srcH = static_cast<float>(sp.colorH);
        cb->alpha = sp.alpha;
        cb->desaturate = sp.desaturate;
        cb->sharpBilinear = sp.sharpBilinear;
        cb->sharpPxX = sp.sharpPxPerSrcX;
        cb->sharpPxY = sp.sharpPxPerSrcY;
        cb->headYawRad = sp.headYawRad;
        cb->bodyYawRad = sp.bodyYawRad;
        cb->headPitchRad = sp.headPitchRad;
        cb->bodyPitchRad = sp.bodyPitchRad;
        cb->neckV = sp.neckV;
        cb->parallaxStrength = sp.parallaxStrength;
        cb->shadeStrength = sp.shadeStrength;
        cb->rimStrength = sp.rimStrength;
        cb->groundAo = sp.groundAo;
        cb->flipSignX = sp.flipSignX;
        cb->rimR = sp.rimR; cb->rimG = sp.rimG; cb->rimB = sp.rimB;
        cb->useRowWarp = sp.useRowWarp ? 1.0f : 0.0f;
        cb->globalAlpha = gAlpha;
        cb->viewW = w;
        cb->viewH = h;
        if (sp.useRowWarp) {
            for (int i = 0; i < 32; ++i) {
                cb->rowWarps[i][0] = sp.rowWarps[i].dxLocal;
                cb->rowWarps[i][1] = 1.0f / std::max(0.25f, sp.rowWarps[i].scaleX);
            }
        }
        cmd->SetGraphicsRootConstantBufferView(0, addr);
        cmd->SetGraphicsRootDescriptorTable(1, srvGpuHandle(cTex->srvSlot));
        cmd->SetGraphicsRootDescriptorTable(2, srvGpuHandle(sTex->srvSlot));
        cmd->DrawInstanced(3, 1, 0, 0);
    }

    // 3. Particles
    if (!scene.particles.empty()) {
        cmd->SetPipelineState(psoParticle_.Get());
        for (const auto& pt : scene.particles) {
            D3D12_GPU_VIRTUAL_ADDRESS addr = 0;
            size_t off = 0;
            auto* cb = static_cast<ParticleCb*>(allocUploadBytes(sizeof(ParticleCb), 256, addr, off));
            if (!cb) break;
            *cb = ParticleCb{
                w, h, pt.centerX, pt.centerY,
                pt.radius, std::cos(pt.rotation), std::sin(pt.rotation), static_cast<float>(pt.shape),
                pt.r, pt.g, pt.b, pt.a, gAlpha, 0.0f, 0.0f, 0.0f
            };
            cmd->SetGraphicsRootConstantBufferView(0, addr);
            cmd->DrawInstanced(3, 1, 0, 0);
        }
    }
}

void D3D12GpuDevice::recordCanvasBlit(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                                      int viewW, int viewH, const CachedTex& tex, float globalAlpha) {
    D3D12_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(viewW), static_cast<float>(viewH), 0.0f, 1.0f};
    D3D12_RECT scissor{0, 0, viewW, viewH};
    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    cmd->RSSetViewports(1, &vp);
    cmd->RSSetScissorRects(1, &scissor);
    const float clearColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    cmd->ClearRenderTargetView(rtv, clearColor, 0, nullptr);

    D3D12_GPU_VIRTUAL_ADDRESS cbAddr = 0, vbAddr = 0;
    size_t cbOff = 0, vbOff = 0;
    auto* cb = static_cast<BlitUiCb*>(allocUploadBytes(sizeof(BlitUiCb), 256, cbAddr, cbOff));
    auto* verts = static_cast<ImDrawVert*>(allocUploadBytes(sizeof(ImDrawVert) * 6, 16, vbAddr, vbOff));
    if (!cb || !verts) return;
    *cb = BlitUiCb{2.0f, -2.0f, -1.0f, 1.0f, 2.0f, globalAlpha, 0.0f, 0.0f};
    constexpr ImU32 kWhite = 0xFFFFFFFFu;
    verts[0] = ImDrawVert{ImVec2(0, 0), ImVec2(0, 0), kWhite};
    verts[1] = ImDrawVert{ImVec2(1, 0), ImVec2(1, 0), kWhite};
    verts[2] = ImDrawVert{ImVec2(1, 1), ImVec2(1, 1), kWhite};
    verts[3] = ImDrawVert{ImVec2(0, 0), ImVec2(0, 0), kWhite};
    verts[4] = ImDrawVert{ImVec2(1, 1), ImVec2(1, 1), kWhite};
    verts[5] = ImDrawVert{ImVec2(0, 1), ImVec2(0, 1), kWhite};

    D3D12_VERTEX_BUFFER_VIEW vbv{vbAddr, sizeof(ImDrawVert) * 6, sizeof(ImDrawVert)};
    cmd->SetPipelineState(psoUi_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &vbv);
    cmd->SetGraphicsRootConstantBufferView(0, cbAddr);
    cmd->SetGraphicsRootDescriptorTable(1, srvGpuHandle(tex.srvSlot));
    cmd->DrawInstanced(6, 1, 0, 0);
}

std::unique_ptr<IGpuOverlaySurface> D3D12GpuDevice::createOverlaySurface(
    void* nativeInstance, const wchar_t* className, bool releaseOnHide) {
    if (!available_) return nullptr;
    auto s = std::make_unique<D3D12OverlaySurface>(*this, static_cast<HINSTANCE>(nativeInstance), className, releaseOnHide);
    if (!s->init()) return nullptr;
    return s;
}

std::unique_ptr<IGpuUiSurface> D3D12GpuDevice::createUiSurface(void* nativeHwnd) {
    if (!available_ || !nativeHwnd) return nullptr;
    return std::make_unique<D3D12UiSurface>(*this, static_cast<HWND>(nativeHwnd));
}

bool D3D12GpuDevice::renderSceneToCanvasForTest(const GpuFrameScene& scene,
                                                Canvas2D& outCanvas,
                                                double* outGpuMs) {
    if (!available_ || scene.widthPx <= 0 || scene.heightPx <= 0) return false;
    auto t0 = std::chrono::steady_clock::now();

    D3D12_HEAP_PROPERTIES hpDef{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = static_cast<UINT64>(scene.widthPx);
    rd.Height = static_cast<UINT>(scene.heightPx);
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE cv{};
    cv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    ComPtr<ID3D12Resource> rt;
    if (FAILED(device_->CreateCommittedResource(&hpDef, D3D12_HEAP_FLAG_NONE, &rd,
                                                D3D12_RESOURCE_STATE_RENDER_TARGET, &cv,
                                                IID_PPV_ARGS(&rt)))) {
        return false;
    }

    D3D12_DESCRIPTOR_HEAP_DESC rhd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    ComPtr<ID3D12DescriptorHeap> rtvHeap;
    if (FAILED(device_->CreateDescriptorHeap(&rhd, IID_PPV_ARGS(&rtvHeap)))) return false;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap->GetCPUDescriptorHandleForHeapStart();
    device_->CreateRenderTargetView(rt.Get(), nullptr, rtv);

    size_t rowBytes = static_cast<size_t>(scene.widthPx) * 4;
    size_t rowPitch = alignUp(rowBytes, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
    D3D12_HEAP_PROPERTIES hpRb{D3D12_HEAP_TYPE_READBACK};
    D3D12_RESOURCE_DESC rbDesc{};
    rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rbDesc.Width = rowPitch * static_cast<size_t>(scene.heightPx);
    rbDesc.Height = 1;
    rbDesc.DepthOrArraySize = 1;
    rbDesc.MipLevels = 1;
    rbDesc.SampleDesc.Count = 1;
    rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> rb;
    if (FAILED(device_->CreateCommittedResource(&hpRb, D3D12_HEAP_FLAG_NONE, &rbDesc,
                                                D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                IID_PPV_ARGS(&rb)))) {
        return false;
    }

    ID3D12GraphicsCommandList* cmd = nullptr;
    if (!beginFrame(cmd)) return false;
    recordSceneDraws(cmd, rtv, scene);
    transition(cmd, rt.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION srcLoc{rt.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = rb.Get();
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLoc.PlacedFootprint.Footprint = {DXGI_FORMAT_B8G8R8A8_UNORM, static_cast<UINT>(scene.widthPx),
                                        static_cast<UINT>(scene.heightPx), 1, static_cast<UINT>(rowPitch)};
    cmd->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
    endFrameAndWait(true);

    auto t1 = std::chrono::steady_clock::now();
    if (outGpuMs) *outGpuMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    uint8_t* mapped = nullptr;
    D3D12_RANGE rr{0, static_cast<SIZE_T>(rbDesc.Width)};
    if (FAILED(rb->Map(0, &rr, reinterpret_cast<void**>(&mapped))) || !mapped) return false;
    outCanvas.resize(scene.widthPx, scene.heightPx);
    for (int y = 0; y < scene.heightPx; ++y) {
        std::memcpy(outCanvas.data() + static_cast<size_t>(y) * rowBytes,
                    mapped + static_cast<size_t>(y) * rowPitch, rowBytes);
    }
    D3D12_RANGE nw{0, 0};
    rb->Unmap(0, &nw);
    return true;
}

// ---------- D3D12OverlaySurface Implementation ----------

D3D12OverlaySurface::D3D12OverlaySurface(D3D12GpuDevice& dev, HINSTANCE inst,
                                         const wchar_t* className, bool releaseOnHide)
    : dev_(dev), inst_(inst), className_(className), releaseOnHide_(releaseOnHide) {
    canvasTexKey_ = dev_.allocPrivateTexKey();
}

D3D12OverlaySurface::~D3D12OverlaySurface() {
    releaseSurface();
    dev_.releaseTexture(canvasTexKey_);
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

bool D3D12OverlaySurface::init() {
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

void D3D12OverlaySurface::releaseSwapChain() {
    dev_.waitForGpuIdle();
    for (uint32_t i = 0; i < kFrameCount; ++i) backBuffers_[i].Reset();
    dcompVisual_.Reset();
    dcompTarget_.Reset();
    swapChain_.Reset();
    width_ = 0;
    height_ = 0;
}

void D3D12OverlaySurface::releaseSurface() {
    releaseSwapChain();
    dev_.releaseTexture(canvasTexKey_);
}

bool D3D12OverlaySurface::ensureSwapChain(int w, int h) {
    w = std::max(1, w);
    h = std::max(1, h);
    if (swapChain_ && w == width_ && h == height_) return true;

    dev_.waitForGpuIdle();
    for (uint32_t i = 0; i < kFrameCount; ++i) backBuffers_[i].Reset();
    if (swapChain_) {
        if (FAILED(swapChain_->ResizeBuffers(kFrameCount, static_cast<UINT>(w), static_cast<UINT>(h),
                                             DXGI_FORMAT_B8G8R8A8_UNORM, 0))) {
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
        if (FAILED(dev_.factory()->CreateSwapChainForComposition(dev_.queue(), &sd, nullptr, &sc1))) {
            return false;
        }
        if (FAILED(sc1.As(&swapChain_))) return false;
        if (FAILED(dev_.dcomp()->CreateTargetForHwnd(hwnd_, TRUE, &dcompTarget_))) return false;
        if (FAILED(dev_.dcomp()->CreateVisual(&dcompVisual_))) return false;
        if (FAILED(dcompVisual_->SetContent(swapChain_.Get()))) return false;
        if (FAILED(dcompTarget_->SetRoot(dcompVisual_.Get()))) return false;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE hRtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < kFrameCount; ++i) {
        if (FAILED(swapChain_->GetBuffer(i, IID_PPV_ARGS(&backBuffers_[i])))) return false;
        dev_.device()->CreateRenderTargetView(backBuffers_[i].Get(), nullptr, hRtv);
        hRtv.ptr += rtvInc_;
    }
    width_ = w;
    height_ = h;
    return true;
}

bool D3D12OverlaySurface::presentScene(const GpuFrameScene& scene, int screenX, int screenY, bool pixelsDirty) {
    if (!hwnd_ || scene.widthPx <= 0 || scene.heightPx <= 0) return false;
    const bool sizeChanged = (!swapChain_ || width_ != scene.widthPx || height_ != scene.heightPx);
    if (!sizeChanged && visible_ && !pixelsDirty && scene.globalAlpha == lastAlpha_) {
        if (screenX != lastX_ || screenY != lastY_) {
            SetWindowPos(hwnd_, nullptr, screenX, screenY, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            lastX_ = screenX;
            lastY_ = screenY;
        }
        return true;
    }
    if (!ensureSwapChain(scene.widthPx, scene.heightPx)) return false;
    if (sizeChanged || !visible_ || screenX != lastX_ || screenY != lastY_) {
        SetWindowPos(hwnd_, HWND_TOPMOST, screenX, screenY, width_, height_, SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        lastX_ = screenX;
        lastY_ = screenY;
    }

    UINT bb = swapChain_->GetCurrentBackBufferIndex();
    ID3D12Resource* rt = backBuffers_[bb].Get();
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += static_cast<SIZE_T>(bb) * rtvInc_;

    ID3D12GraphicsCommandList* cmd = nullptr;
    if (!dev_.beginFrame(cmd)) return false;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {rt, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
    cmd->ResourceBarrier(1, &b);
    dev_.recordSceneDraws(cmd, rtv, scene);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    cmd->ResourceBarrier(1, &b);
    dev_.endFrameAndWait(false);

    swapChain_->Present(0, 0);
    dev_.dcomp()->Commit();
    lastAlpha_ = scene.globalAlpha;
    if (!visible_) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        visible_ = true;
    }
    return true;
}

bool D3D12OverlaySurface::presentCanvas(const Canvas2D& canvas, int screenX, int screenY,
                                        uint8_t globalAlpha, bool pixelsDirty) {
    if (!hwnd_ || canvas.width() <= 0 || canvas.height() <= 0) return false;
    const bool sizeChanged = (!swapChain_ || width_ != canvas.width() || height_ != canvas.height());
    if (!sizeChanged && visible_ && !pixelsDirty && globalAlpha == lastAlpha_) {
        if (screenX != lastX_ || screenY != lastY_) {
            SetWindowPos(hwnd_, nullptr, screenX, screenY, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            lastX_ = screenX;
            lastY_ = screenY;
        }
        return true;
    }
    if (!ensureSwapChain(canvas.width(), canvas.height())) return false;
    if (sizeChanged || !visible_ || screenX != lastX_ || screenY != lastY_) {
        SetWindowPos(hwnd_, HWND_TOPMOST, screenX, screenY, width_, height_, SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        lastX_ = screenX;
        lastY_ = screenY;
    }

    UINT bb = swapChain_->GetCurrentBackBufferIndex();
    ID3D12Resource* rt = backBuffers_[bb].Get();
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += static_cast<SIZE_T>(bb) * rtvInc_;

    ID3D12GraphicsCommandList* cmd = nullptr;
    if (!dev_.beginFrame(cmd)) return false;
    CachedTex* tex = dev_.ensureTexture(canvasTexKey_, canvas.width(), canvas.height(),
                                        DXGI_FORMAT_B8G8R8A8_UNORM, canvas.data(),
                                        static_cast<size_t>(canvas.width()) * 4,
                                        pixelsDirty || sizeChanged, cmd);
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {rt, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
    cmd->ResourceBarrier(1, &b);
    if (tex) {
        dev_.recordCanvasBlit(cmd, rtv, width_, height_, *tex, static_cast<float>(globalAlpha) * (1.0f / 255.0f));
    }
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    cmd->ResourceBarrier(1, &b);
    dev_.endFrameAndWait(false);

    swapChain_->Present(0, 0);
    dev_.dcomp()->Commit();
    lastAlpha_ = globalAlpha;
    if (!visible_) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        visible_ = true;
    }
    return true;
}

void D3D12OverlaySurface::hide() {
    if (hwnd_ && visible_) {
        ShowWindow(hwnd_, SW_HIDE);
        visible_ = false;
    }
    if (releaseOnHide_) {
        releaseSurface();
    }
}

void D3D12OverlaySurface::ensureTopmost() {
    if (!hwnd_ || !visible_) return;
    HWND prev = GetWindow(hwnd_, GW_HWNDPREV);
    if (!prev) return;
    if ((GetWindowLongPtrW(prev, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0) return;
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

// ---------- D3D12UiSurface Implementation ----------

D3D12UiSurface::D3D12UiSurface(D3D12GpuDevice& dev, HWND hwnd)
    : dev_(dev), hwnd_(hwnd) {
    previewKey_ = dev_.allocPrivateTexKey();
}

D3D12UiSurface::~D3D12UiSurface() {
    releaseSurface();
}

void D3D12UiSurface::resize(int w, int h) {
    targetW_ = std::max(1, w);
    targetH_ = std::max(1, h);
}

void D3D12UiSurface::releaseSurface() {
    dev_.waitForGpuIdle();
    for (uint32_t i = 0; i < kFrameCount; ++i) backBuffers_[i].Reset();
    swapChain_.Reset();
    rtvHeap_.Reset();
    for (uint64_t k : ownedTexKeys_) dev_.releaseTexture(k);
    ownedTexKeys_.clear();
    dev_.releaseTexture(previewKey_);
    width_ = height_ = 0;
}

bool D3D12UiSurface::ensureSwapChain(int w, int h) {
    w = std::max(1, w);
    h = std::max(1, h);
    if (swapChain_ && w == width_ && h == height_) return true;

    dev_.waitForGpuIdle();
    for (uint32_t i = 0; i < kFrameCount; ++i) backBuffers_[i].Reset();
    if (!rtvHeap_) {
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kFrameCount, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        if (FAILED(dev_.device()->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtvHeap_)))) return false;
        rtvInc_ = dev_.device()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    }
    if (swapChain_) {
        if (FAILED(swapChain_->ResizeBuffers(kFrameCount, static_cast<UINT>(w), static_cast<UINT>(h),
                                             DXGI_FORMAT_B8G8R8A8_UNORM, 0))) {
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
        if (FAILED(dev_.factory()->CreateSwapChainForHwnd(dev_.queue(), hwnd_, &sd, nullptr, nullptr, &sc1))) {
            return false;
        }
        if (FAILED(sc1.As(&swapChain_))) return false;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE hRtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < kFrameCount; ++i) {
        if (FAILED(swapChain_->GetBuffer(i, IID_PPV_ARGS(&backBuffers_[i])))) return false;
        dev_.device()->CreateRenderTargetView(backBuffers_[i].Get(), nullptr, hRtv);
        hRtv.ptr += rtvInc_;
    }
    width_ = w;
    height_ = h;
    return true;
}

bool D3D12UiSurface::renderImGui(ImDrawData* drawData, const Canvas2D* previewCanvas,
                                 uint64_t previewTexId, uint32_t clearColorBgra) {
    if (!drawData || !hwnd_) return false;
    int fbW = std::max(targetW_, static_cast<int>(std::ceil(drawData->DisplaySize.x * drawData->FramebufferScale.x)));
    int fbH = std::max(targetH_, static_cast<int>(std::ceil(drawData->DisplaySize.y * drawData->FramebufferScale.y)));
    if (!ensureSwapChain(fbW, fbH)) return false;

    UINT bb = swapChain_->GetCurrentBackBufferIndex();
    ID3D12Resource* rt = backBuffers_[bb].Get();
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += static_cast<SIZE_T>(bb) * rtvInc_;

    ID3D12GraphicsCommandList* cmd = nullptr;
    if (!dev_.beginFrame(cmd)) return false;

    // Upload ImGui font/dynamic textures
    std::unordered_map<ImTextureID, std::pair<uint32_t, float>> idToSrv;
    if (drawData->Textures) {
        for (ImTextureData* tex : *drawData->Textures) {
            if (tex->Status == ImTextureStatus_WantDestroy) {
                if (tex->TexID != ImTextureID_Invalid) {
                    dev_.releaseTexture(static_cast<uint64_t>(tex->TexID));
                    tex->SetTexID(ImTextureID_Invalid);
                }
                tex->SetStatus(ImTextureStatus_Destroyed);
                continue;
            }
            uint64_t key = 0x8000000000000000ULL | static_cast<uint64_t>(tex->UniqueID);
            bool needUp = (tex->Status == ImTextureStatus_WantCreate || tex->Status == ImTextureStatus_WantUpdates);
            DXGI_FORMAT fmt = (tex->Format == ImTextureFormat_Alpha8) ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
            size_t rowBytes = static_cast<size_t>(tex->Width) * ((tex->Format == ImTextureFormat_Alpha8) ? 1u : 4u);
            CachedTex* ct = dev_.ensureTexture(key, tex->Width, tex->Height, fmt, tex->Pixels, rowBytes, needUp, cmd);
            if (ct) {
                if (tex->Status == ImTextureStatus_WantCreate) {
                    ownedTexKeys_.push_back(key);
                }
                tex->SetTexID(static_cast<ImTextureID>(key));
                tex->SetStatus(ImTextureStatus_OK);
                idToSrv[tex->GetTexID()] = {ct->srvSlot, (tex->Format == ImTextureFormat_Alpha8) ? 1.0f : 0.0f};
            }
        }
    }
    if (previewCanvas && previewCanvas->width() > 0 && previewCanvas->height() > 0) {
        CachedTex* pt = dev_.ensureTexture(previewKey_, previewCanvas->width(), previewCanvas->height(),
                                           DXGI_FORMAT_B8G8R8A8_UNORM, previewCanvas->data(),
                                           static_cast<size_t>(previewCanvas->width()) * 4, true, cmd);
        if (pt) {
            idToSrv[static_cast<ImTextureID>(previewTexId)] = {pt->srvSlot, 2.0f};
        }
    }

    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {rt, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
    cmd->ResourceBarrier(1, &b);

    float cr = ((clearColorBgra >> 16) & 0xFFu) * (1.0f / 255.0f);
    float cg = ((clearColorBgra >> 8) & 0xFFu) * (1.0f / 255.0f);
    float cb = (clearColorBgra & 0xFFu) * (1.0f / 255.0f);
    float ca = ((clearColorBgra >> 24) & 0xFFu) * (1.0f / 255.0f);
    const float clearCol[4] = {cr, cg, cb, ca};
    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    cmd->ClearRenderTargetView(rtv, clearCol, 0, nullptr);

    D3D12_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
    cmd->RSSetViewports(1, &vp);
    cmd->SetPipelineState(dev_.psoUi());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    float L = drawData->DisplayPos.x;
    float R = L + drawData->DisplaySize.x;
    float T = drawData->DisplayPos.y;
    float B = T + drawData->DisplaySize.y;
    float sx = 2.0f / std::max(1.0f, R - L);
    float sy = -2.0f / std::max(1.0f, B - T);
    float ox = -(R + L) / std::max(1.0f, R - L);
    float oy = (T + B) / std::max(1.0f, B - T);

    // Pre-allocate 3 CBs (one per shader mode) to avoid per-draw CB churn.
    D3D12_GPU_VIRTUAL_ADDRESS modeCbs[3]{};
    for (int m = 0; m < 3; ++m) {
        size_t off = 0;
        auto* p = static_cast<BlitUiCb*>(dev_.allocUploadBytes(sizeof(BlitUiCb), 256, modeCbs[m], off));
        if (p) *p = BlitUiCb{sx, sy, ox, oy, static_cast<float>(m), 1.0f, 0.0f, 0.0f};
    }

    ImVec2 clipOff = drawData->DisplayPos;
    ImVec2 clipScale = drawData->FramebufferScale;
    for (int n = 0; n < drawData->CmdLists.Size; ++n) {
        const ImDrawList* dl = drawData->CmdLists[n];
        if (dl->VtxBuffer.Size == 0 || dl->IdxBuffer.Size == 0) continue;
        size_t vbBytes = static_cast<size_t>(dl->VtxBuffer.Size) * sizeof(ImDrawVert);
        size_t ibBytes = static_cast<size_t>(dl->IdxBuffer.Size) * sizeof(ImDrawIdx);
        D3D12_GPU_VIRTUAL_ADDRESS vbAddr = 0, ibAddr = 0;
        size_t vbOff = 0, ibOff = 0;
        void* vbDst = dev_.allocUploadBytes(vbBytes, 16, vbAddr, vbOff);
        void* ibDst = dev_.allocUploadBytes(ibBytes, 16, ibAddr, ibOff);
        if (!vbDst || !ibDst) break;
        std::memcpy(vbDst, dl->VtxBuffer.Data, vbBytes);
        std::memcpy(ibDst, dl->IdxBuffer.Data, ibBytes);

        D3D12_VERTEX_BUFFER_VIEW vbv{vbAddr, static_cast<UINT>(vbBytes), sizeof(ImDrawVert)};
        D3D12_INDEX_BUFFER_VIEW ibv{ibAddr, static_cast<UINT>(ibBytes), sizeof(ImDrawIdx) == 2 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT};
        cmd->IASetVertexBuffers(0, 1, &vbv);
        cmd->IASetIndexBuffer(&ibv);

        for (int ci = 0; ci < dl->CmdBuffer.Size; ++ci) {
            const ImDrawCmd& pc = dl->CmdBuffer[ci];
            if (pc.UserCallback) {
                pc.UserCallback(dl, &pc);
                continue;
            }
            LONG cl = std::max<LONG>(0, static_cast<LONG>((pc.ClipRect.x - clipOff.x) * clipScale.x));
            LONG ct = std::max<LONG>(0, static_cast<LONG>((pc.ClipRect.y - clipOff.y) * clipScale.y));
            LONG cr_ = std::min<LONG>(width_, static_cast<LONG>((pc.ClipRect.z - clipOff.x) * clipScale.x));
            LONG cb_ = std::min<LONG>(height_, static_cast<LONG>((pc.ClipRect.w - clipOff.y) * clipScale.y));
            if (cr_ <= cl || cb_ <= ct) continue;
            D3D12_RECT rc{cl, ct, cr_, cb_};
            cmd->RSSetScissorRects(1, &rc);

            ImTextureID tid = pc.GetTexID();
            uint32_t srvSlot = dev_.whiteTexSlot();
            int mode = 0;
            auto it = idToSrv.find(tid);
            if (it != idToSrv.end()) {
                srvSlot = it->second.first;
                mode = static_cast<int>(it->second.second);
            }
            cmd->SetGraphicsRootConstantBufferView(0, modeCbs[std::clamp(mode, 0, 2)]);
            cmd->SetGraphicsRootDescriptorTable(1, dev_.srvGpuHandle(srvSlot));
            cmd->DrawIndexedInstanced(pc.ElemCount, 1, pc.IdxOffset, static_cast<INT>(pc.VtxOffset), 0);
        }
    }

    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    cmd->ResourceBarrier(1, &b);
    dev_.endFrameAndWait(false);
    swapChain_->Present(0, 0);
    return true;
}

} // namespace

std::unique_ptr<IGpuDevice> createD3D12GpuDevice() {
    auto dev = std::make_unique<D3D12GpuDevice>();
    if (!dev->init()) return nullptr;
    return dev;
}

std::unique_ptr<IGpuDevice> createPlatformGpuDevice() {
    return createD3D12GpuDevice();
}

} // namespace ac::gpu

#endif // _WIN32
