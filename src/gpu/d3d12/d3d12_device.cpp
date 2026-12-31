#include "d3d12_backend.h"

#ifdef _WIN32

#include "d3d12_device.h"
#include "d3d12_dog_sdf3d_shader.h"
#include "d3d12_mesh3d_shaders.h"
#include "d3d12_shaders.h"
#ifdef AC_HAS_PRECOMPILED_DOG_SDF3D
#include "dog_sdf3d_vs_dxbc.h"
#include "dog_sdf3d_ps_dxbc.h"
#else
#include "dog_sdf3d_hlsl_fallback.h"
#endif

#include "core/math_utils.h"
#include "imgui.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace ac::gpu::d3d12_detail {

// ---------- Dynamic DLL Loader ----------

bool GpuDlls::load() {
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

GpuDlls::~GpuDlls() {
    if (d3dcompiler) FreeLibrary(d3dcompiler);
    if (dcomp) FreeLibrary(dcomp);
    if (dxgi) FreeLibrary(dxgi);
    if (d3d12) FreeLibrary(d3d12);
}

// ---------- D3D12GpuDevice ----------

D3D12GpuDevice::~D3D12GpuDevice() {
    if (available_ && !deviceLost_) {
        waitForGpuIdle();
    }
    textures_.clear();
    meshes3D_.clear();
    retiredResources_.clear();
    retiredSrvs_.clear();
    for (auto& bufList : frameStagingBuffers_) bufList.clear();
    if (uploadBuf_ && uploadPtr_) {
        uploadBuf_->Unmap(0, nullptr);
        uploadPtr_ = nullptr;
    }
    if (fenceEvent_) {
        CloseHandle(fenceEvent_);
        fenceEvent_ = nullptr;
    }
}

void D3D12GpuDevice::markDeviceLost() {
    deviceLost_ = true;
}

bool D3D12GpuDevice::checkDeviceLost(HRESULT hr) {
    if (hr == DXGI_ERROR_DEVICE_REMOVED ||
        hr == DXGI_ERROR_DEVICE_RESET ||
        hr == DXGI_ERROR_DEVICE_HUNG ||
        hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR) {
        deviceLost_ = true;
        return true;
    }
    if (device_ && FAILED(device_->GetDeviceRemovedReason())) {
        deviceLost_ = true;
        return true;
    }
    return false;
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

bool D3D12GpuDevice::selectHardwareAdapter(ComPtr<IDXGIAdapter1>& outAdapter) const {
    outAdapter.Reset();
    bool bestHasOutput = false;
    SIZE_T bestVram = 0;

    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> ad;
        if (factory_->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(ad->GetDesc1(&desc))) continue;
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        if (FAILED(dlls_.createDevice(ad.Get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr))) {
            continue;
        }
        ComPtr<IDXGIOutput> output;
        const bool hasOutput = SUCCEEDED(ad->EnumOutputs(0, &output));
        const SIZE_T vram = desc.DedicatedVideoMemory;
        const bool better = !outAdapter ||
                            (hasOutput && !bestHasOutput) ||
                            (hasOutput == bestHasOutput && vram > bestVram);
        if (better) {
            outAdapter = std::move(ad);
            bestHasOutput = hasOutput;
            bestVram = vram;
        }
    }
    return outAdapter != nullptr;
}

bool D3D12GpuDevice::init() {
    if (!dlls_.load()) return false;
    if (FAILED(dlls_.createFactory(IID_PPV_ARGS(&factory_)))) return false;

    ComPtr<IDXGIAdapter1> chosen;
    if (!selectHardwareAdapter(chosen)) return false;
    DXGI_ADAPTER_DESC1 chosenDesc{};
    if (SUCCEEDED(chosen->GetDesc1(&chosenDesc))) {
        int needed = WideCharToMultiByte(CP_UTF8, 0, chosenDesc.Description, -1, nullptr, 0, nullptr, nullptr);
        if (needed > 1) {
            adapterName_.assign(static_cast<size_t>(needed - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, chosenDesc.Description, -1, adapterName_.data(), needed, nullptr, nullptr);
        }
    }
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

    ID3D12GraphicsCommandList* cmd = nullptr;
    if (!beginFrame(cmd)) return false;
    const uint8_t whitePx[4] = {255, 255, 255, 255};
    CachedTex* wt = ensureTexture(kWhiteTexKey, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, whitePx, 4, true, cmd);
    if (!wt) {
        submitFrame(true);
        return false;
    }
    whiteTexSlot_ = wt->srvSlot;
    submitFrame(true);

    available_ = !deviceLost_;
    return available_;
}

ComPtr<ID3DBlob> D3D12GpuDevice::compileShader(const char* src, const char* target, UINT optFlag, const char* entry) const {
    ComPtr<ID3DBlob> blob, err;
    const UINT flags = optFlag | D3DCOMPILE_ENABLE_STRICTNESS;
    if (FAILED(dlls_.compile(src, std::strlen(src), nullptr, nullptr, nullptr, entry, target, flags, 0, &blob, &err))) {
        if (err && err->GetBufferPointer()) {
            OutputDebugStringA(static_cast<const char*>(err->GetBufferPointer()));
        }
        return nullptr;
    }
    return blob;
}

bool D3D12GpuDevice::createGraphicsPso(D3D12_SHADER_BYTECODE vs, D3D12_SHADER_BYTECODE ps,
                                       const D3D12_INPUT_ELEMENT_DESC* elems, UINT numElems,
                                       D3D12_CULL_MODE cullMode, bool depthEnable, bool frontCcw,
                                       ComPtr<ID3D12PipelineState>& out) {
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
    rast.CullMode = cullMode;
    rast.FrontCounterClockwise = frontCcw ? TRUE : FALSE;
    rast.DepthClipEnable = depthEnable ? TRUE : FALSE;

    D3D12_DEPTH_STENCIL_DESC ds{};
    ds.DepthEnable = depthEnable ? TRUE : FALSE;
    ds.DepthWriteMask = depthEnable ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    ds.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    ds.StencilEnable = FALSE;

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature = rootSig_.Get();
    pd.VS = vs;
    pd.PS = ps;
    pd.BlendState = blend;
    pd.SampleMask = UINT_MAX;
    pd.RasterizerState = rast;
    pd.DepthStencilState = ds;
    pd.InputLayout = {elems, numElems};
    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = 1;
    pd.RTVFormats[0] = DXGI_FORMAT_B8G8R8A8_UNORM;
    pd.DSVFormat = depthEnable ? DXGI_FORMAT_D32_FLOAT : DXGI_FORMAT_UNKNOWN;
    pd.SampleDesc.Count = 1;
    const HRESULT hr = device_->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&out));
    if (FAILED(hr)) {
        checkDeviceLost(hr);
        OutputDebugStringA("D3D12GpuDevice::createGraphicsPso failed\n");
        return false;
    }
    return true;
}

bool D3D12GpuDevice::createGraphicsPso(ID3DBlob* vs, ID3DBlob* ps, const D3D12_INPUT_ELEMENT_DESC* elems, UINT numElems,
                                       D3D12_CULL_MODE cullMode, bool depthEnable, bool frontCcw,
                                       ComPtr<ID3D12PipelineState>& out) {
    return createGraphicsPso({vs->GetBufferPointer(), vs->GetBufferSize()},
                             {ps->GetBufferPointer(), ps->GetBufferSize()},
                             elems, numElems, cullMode, depthEnable, frontCcw, out);
}

bool D3D12GpuDevice::ensureDogSdf3DPipeline() {
    if (psoDogSdf3D_) return true;
    if (dogSdf3DCompileFailed_ || deviceLost_ || !device_ || !rootSig_) return false;
#ifdef AC_HAS_PRECOMPILED_DOG_SDF3D
    const D3D12_SHADER_BYTECODE vs{kDogSdf3DVsDxbc, sizeof(kDogSdf3DVsDxbc)};
    const D3D12_SHADER_BYTECODE ps{kDogSdf3DPsDxbc, sizeof(kDogSdf3DPsDxbc)};
    if (!createGraphicsPso(vs, ps, nullptr, 0, D3D12_CULL_MODE_NONE, false, false, psoDogSdf3D_)) {
        if (!deviceLost_) dogSdf3DCompileFailed_ = true;
        return false;
    }
#else
    // Runtime fallback uses -O1 (instead of build-time /O3 DXBC) to cut first-frame FXC compile stall.
    auto dogVs = compileShader(kDogSdf3DHlsl, "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL1, "vsMain");
    auto dogPs = compileShader(kDogSdf3DHlsl, "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL1, "psMain");
    if (!dogVs || !dogPs ||
        !createGraphicsPso(dogVs.Get(), dogPs.Get(), nullptr, 0, D3D12_CULL_MODE_NONE, false, false, psoDogSdf3D_)) {
        if (!deviceLost_) dogSdf3DCompileFailed_ = true;
        return false;
    }
#endif
    return true;
}

bool D3D12GpuDevice::compilePipelines() {
    D3D12_DESCRIPTOR_RANGE r0{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};
    D3D12_DESCRIPTOR_RANGE r1{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};

    D3D12_ROOT_PARAMETER params[4]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[1].Descriptor.ShaderRegister = 1;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[2].DescriptorTable = {1, &r0};
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[3].DescriptorTable = {1, &r1};
    params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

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
    rsd.NumParameters = 4;
    rsd.pParameters = params;
    rsd.NumStaticSamplers = 2;
    rsd.pStaticSamplers = samplers;
    rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    using FnSerSig = HRESULT(WINAPI*)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**);
    auto serSig = reinterpret_cast<FnSerSig>(GetProcAddress(dlls_.d3d12, "D3D12SerializeRootSignature"));
    if (!serSig) return false;

    ComPtr<ID3DBlob> sigBlob, errBlob;
    if (FAILED(serSig(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob))) {
        if (errBlob && errBlob->GetBufferPointer()) {
            OutputDebugStringA(static_cast<const char*>(errBlob->GetBufferPointer()));
        }
        return false;
    }
    if (FAILED(device_->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&rootSig_)))) {
        return false;
    }

    auto compile = [&](const char* src, const char* target) -> ComPtr<ID3DBlob> {
        return compileShader(src, target, D3DCOMPILE_OPTIMIZATION_LEVEL1);
    };

    auto fsVs = compile(kFullscreenVs, "vs_5_0");
    auto shPs = compile(kShadowPs, "ps_5_0");
    auto ptPs = compile(kParticlePs, "ps_5_0");
    auto vlVs = compile(kVolumetricVs, "vs_5_0");
    auto vlPs = compile(kVolumetricPs, "ps_5_0");
    auto uiVs = compile(kUiVs, "vs_5_0");
    auto uiPs = compile(kUiPs, "ps_5_0");
    auto m2Vs = compile(kMesh2DVs, "vs_5_0");
    auto m2Ps = compile(kMesh2DPs, "ps_5_0");
    auto m3Vs = compile(kMesh3DVs, "vs_5_0");
    auto m3OutlinePs = compile(kMesh3DOutlinePs, "ps_5_0");
    auto m3ToonPs = compile(kMesh3DToonPs, "ps_5_0");
    if (!fsVs || !shPs || !ptPs || !vlVs || !vlPs || !uiVs || !uiPs ||
        !m2Vs || !m2Ps || !m3Vs || !m3OutlinePs || !m3ToonPs) {
        return false;
    }

    auto makePso = [&](ID3DBlob* vs, ID3DBlob* ps, const D3D12_INPUT_ELEMENT_DESC* elems, UINT numElems,
                       D3D12_CULL_MODE cullMode, bool depthEnable, bool frontCcw,
                       ComPtr<ID3D12PipelineState>& out) -> bool {
        return createGraphicsPso(vs, ps, elems, numElems, cullMode, depthEnable, frontCcw, out);
    };

    D3D12_INPUT_ELEMENT_DESC uiElems[3] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(ImDrawVert, pos)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(ImDrawVert, uv)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, static_cast<UINT>(offsetof(ImDrawVert, col)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
    };
    D3D12_INPUT_ELEMENT_DESC mesh2DElems[2] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(GpuMesh2DVert, x)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(GpuMesh2DVert, u)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
    };
    D3D12_INPUT_ELEMENT_DESC mesh3DElems[5] = {
        {"POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0, static_cast<UINT>(offsetof(GpuVertex3D, px)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, static_cast<UINT>(offsetof(GpuVertex3D, nx)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,       0, static_cast<UINT>(offsetof(GpuVertex3D, u)),  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT,      0, static_cast<UINT>(offsetof(GpuVertex3D, j)),  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"BLENDWEIGHT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, static_cast<UINT>(offsetof(GpuVertex3D, w)),  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
    };

    // glTF 2.0 uses CCW front-facing winding; FrontCounterClockwise=TRUE keeps toon front faces and culls them for back-face outline extrusion.
    return makePso(fsVs.Get(), shPs.Get(), nullptr, 0, D3D12_CULL_MODE_NONE, false, false, psoShadow_) &&
           makePso(fsVs.Get(), ptPs.Get(), nullptr, 0, D3D12_CULL_MODE_NONE, false, false, psoParticle_) &&
           makePso(vlVs.Get(), vlPs.Get(), nullptr, 0, D3D12_CULL_MODE_NONE, false, false, psoVolumetric_) &&
           makePso(uiVs.Get(), uiPs.Get(), uiElems, 3, D3D12_CULL_MODE_NONE, false, false, psoUi_) &&
           makePso(m2Vs.Get(), m2Ps.Get(), mesh2DElems, 2, D3D12_CULL_MODE_NONE, false, false, psoMesh2D_) &&
           makePso(m3Vs.Get(), m3OutlinePs.Get(), mesh3DElems, 5, D3D12_CULL_MODE_FRONT, true, true, psoMesh3DOutline_) &&
           makePso(m3Vs.Get(), m3ToonPs.Get(), mesh3DElems, 5, D3D12_CULL_MODE_BACK, true, true, psoMesh3DToon_) &&
           makePso(m3Vs.Get(), m3ToonPs.Get(), mesh3DElems, 5, D3D12_CULL_MODE_NONE, true, true, psoMesh3DToonDoubleSided_);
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

void D3D12GpuDevice::retireResource(ComPtr<ID3D12Resource> res, uint64_t fence) {
    if (!res) return;
    retiredResources_.push_back(RetiredResource{std::move(res), fence});
}

void D3D12GpuDevice::retireSrvSlot(uint32_t slot, uint64_t fence) {
    if (slot < kMaxSrvDescriptors) {
        retiredSrvs_.push_back(RetiredSrv{slot, fence});
    }
}

void D3D12GpuDevice::reclaimRetired() {
    if (!fence_) return;
    const uint64_t completed = fence_->GetCompletedValue();
    if (completed == UINT64_MAX) {
        markDeviceLost();
        return;
    }
    auto resIt = std::remove_if(retiredResources_.begin(), retiredResources_.end(),
                                [completed](const RetiredResource& r) { return r.fence <= completed; });
    retiredResources_.erase(resIt, retiredResources_.end());

    auto srvIt = std::remove_if(retiredSrvs_.begin(), retiredSrvs_.end(),
                                [this, completed](const RetiredSrv& s) {
                                    if (s.fence <= completed) {
                                        freeSrvs_.push_back(s.slot);
                                        return true;
                                    }
                                    return false;
                                });
    retiredSrvs_.erase(srvIt, retiredSrvs_.end());
}

void D3D12GpuDevice::waitForFence(uint64_t targetVal) {
    if (deviceLost_ || !fence_ || !fenceEvent_ || targetVal == 0) return;
    const uint64_t completed = fence_->GetCompletedValue();
    if (completed == UINT64_MAX) {
        markDeviceLost();
        return;
    }
    if (completed >= targetVal) return;
    if (FAILED(fence_->SetEventOnCompletion(targetVal, fenceEvent_))) {
        markDeviceLost();
        return;
    }
    const DWORD waitRc = WaitForSingleObject(fenceEvent_, 2000);
    if (waitRc != WAIT_OBJECT_0) {
        markDeviceLost();
        return;
    }
    const uint64_t after = fence_->GetCompletedValue();
    if (after == UINT64_MAX || after < targetVal) {
        markDeviceLost();
    }
}

void D3D12GpuDevice::waitForGpuIdleInternal(bool clearActiveStaging) {
    if (deviceLost_ || !queue_ || !fence_ || !fenceEvent_) return;
    ++fenceValue_;
    const HRESULT hr = queue_->Signal(fence_.Get(), fenceValue_);
    if (FAILED(hr)) {
        checkDeviceLost(hr);
        return;
    }
    waitForFence(fenceValue_);
    reclaimRetired();
    if (clearActiveStaging) {
        for (auto& bufList : frameStagingBuffers_) bufList.clear();
    } else {
        for (size_t i = 0; i < std::size(frameStagingBuffers_); ++i) {
            if (static_cast<int>(i) != frameIdx_) frameStagingBuffers_[i].clear();
        }
    }
}

void D3D12GpuDevice::waitForGpuIdle() {
    waitForGpuIdleInternal(true);
}

bool D3D12GpuDevice::beginFrame(ID3D12GraphicsCommandList*& outCmd) {
    outCmd = nullptr;
    if (deviceLost_) return false;
    ++frameCounter_;
    waitForFence(slotFence_[frameIdx_]);
    if (deviceLost_) return false;
    reclaimRetired();
    frameStagingBuffers_[frameIdx_].clear();

    HRESULT hr = allocs_[frameIdx_]->Reset();
    if (FAILED(hr)) {
        checkDeviceLost(hr);
        return false;
    }
    hr = cmdList_->Reset(allocs_[frameIdx_].Get(), nullptr);
    if (FAILED(hr)) {
        checkDeviceLost(hr);
        return false;
    }
    uploadCursor_ = (frameIdx_ == 0) ? 0u : (kUploadHeapBytes / 2u);
    ID3D12DescriptorHeap* heaps[1] = {srvHeap_.Get()};
    cmdList_->SetDescriptorHeaps(1, heaps);
    cmdList_->SetGraphicsRootSignature(rootSig_.Get());
    outCmd = cmdList_.Get();
    return true;
}

uint64_t D3D12GpuDevice::submitFrame(bool waitForCompletion) {
    if (deviceLost_) return 0;
    HRESULT hr = cmdList_->Close();
    if (FAILED(hr)) {
        checkDeviceLost(hr);
        return 0;
    }
    ID3D12CommandList* lists[1] = {cmdList_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    ++fenceValue_;
    hr = queue_->Signal(fence_.Get(), fenceValue_);
    if (FAILED(hr)) {
        checkDeviceLost(hr);
        return 0;
    }
    const uint64_t signaled = fenceValue_;
    slotFence_[frameIdx_] = signaled;
    if (waitForCompletion) {
        waitForFence(signaled);
        reclaimRetired();
        frameStagingBuffers_[frameIdx_].clear();
    }
    frameIdx_ = (frameIdx_ + 1u) % kFrameCount;
    return signaled;
}

UploadSlice D3D12GpuDevice::allocTransientStaging(size_t bytes) {
    UploadSlice s{};
    if (deviceLost_ || bytes == 0) return s;
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = static_cast<UINT64>(alignUp(bytes, 256));
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ComPtr<ID3D12Resource> buf;
    const HRESULT hr = device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                         D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                         IID_PPV_ARGS(&buf));
    if (FAILED(hr)) {
        checkDeviceLost(hr);
        return s;
    }
    uint8_t* ptr = nullptr;
    D3D12_RANGE noRead{0, 0};
    if (FAILED(buf->Map(0, &noRead, reinterpret_cast<void**>(&ptr))) || !ptr) {
        return s;
    }
    s.resource = buf.Get();
    s.cpuPtr = ptr;
    s.gpuAddr = buf->GetGPUVirtualAddress();
    s.offset = 0;
    frameStagingBuffers_[frameIdx_].push_back(std::move(buf));
    return s;
}

UploadSlice D3D12GpuDevice::allocUpload(size_t bytes, size_t alignment) {
    UploadSlice s{};
    if (deviceLost_ || bytes == 0) return s;
    const size_t halfStart = (frameIdx_ == 0) ? 0u : (kUploadHeapBytes / 2u);
    const size_t halfEnd = halfStart + (kUploadHeapBytes / 2u);
    const size_t aligned = alignUp(uploadCursor_, alignment);
    if (aligned + bytes <= halfEnd) {
        uploadCursor_ = aligned + bytes;
        s.resource = uploadBuf_.Get();
        s.cpuPtr = uploadPtr_ + aligned;
        s.gpuAddr = uploadBuf_->GetGPUVirtualAddress() + aligned;
        s.offset = aligned;
        return s;
    }
    return allocTransientStaging(bytes);
}

CachedTex* D3D12GpuDevice::findTexture(uint64_t key) {
    auto it = textures_.find(key);
    return (it != textures_.end()) ? &it->second : nullptr;
}

CachedTex* D3D12GpuDevice::uploadTextureRegion(CachedTex& tex, const uint8_t* src, size_t srcRowBytes,
                                               const TextureSubRect& rect, ID3D12GraphicsCommandList* cmd) {
    if (!src || rect.w <= 0 || rect.h <= 0) return nullptr;
    const size_t bpp = (tex.format == DXGI_FORMAT_R8_UNORM) ? 1u : 4u;
    const size_t copyRowBytes = static_cast<size_t>(rect.w) * bpp;
    const size_t dstPitch = alignUp(copyRowBytes, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
    const size_t totalBytes = dstPitch * static_cast<size_t>(rect.h);

    UploadSlice slice = allocUpload(totalBytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
    if (!slice.valid()) return nullptr;

    for (int y = 0; y < rect.h; ++y) {
        const uint8_t* srcRow = src + static_cast<size_t>(rect.y + y) * srcRowBytes + static_cast<size_t>(rect.x) * bpp;
        std::memcpy(slice.cpuPtr + static_cast<size_t>(y) * dstPitch, srcRow, copyRowBytes);
    }

    D3D12_TEXTURE_COPY_LOCATION srcLoc{};
    srcLoc.pResource = slice.resource;
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    srcLoc.PlacedFootprint.Offset = slice.offset;
    srcLoc.PlacedFootprint.Footprint.Format = tex.format;
    srcLoc.PlacedFootprint.Footprint.Width = static_cast<UINT>(rect.w);
    srcLoc.PlacedFootprint.Footprint.Height = static_cast<UINT>(rect.h);
    srcLoc.PlacedFootprint.Footprint.Depth = 1;
    srcLoc.PlacedFootprint.Footprint.RowPitch = static_cast<UINT>(dstPitch);

    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = tex.res.Get();
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dstLoc.SubresourceIndex = 0;

    D3D12_BOX srcBox{0, 0, 0, static_cast<UINT>(rect.w), static_cast<UINT>(rect.h), 1};
    cmd->CopyTextureRegion(&dstLoc, static_cast<UINT>(rect.x), static_cast<UINT>(rect.y), 0, &srcLoc, &srcBox);
    return &tex;
}

CachedTex* D3D12GpuDevice::ensureTexture(uint64_t key, int w, int h, DXGI_FORMAT fmt,
                                         const uint8_t* src, size_t srcRowBytes,
                                         bool alwaysReupload, ID3D12GraphicsCommandList* cmd) {
    if (deviceLost_ || w <= 0 || h <= 0) return nullptr;
    auto it = textures_.find(key);
    const bool needCreate = (it == textures_.end() || it->second.width != w ||
                             it->second.height != h || it->second.format != fmt);
    if (!needCreate && !alwaysReupload) {
        it->second.lastUsedFrame = frameCounter_;
        return &it->second;
    }
    if (!src) return nullptr;

    if (needCreate) {
        if (it != textures_.end()) {
            const uint64_t retireFence = nextFenceValue();
            retireResource(std::move(it->second.res), retireFence);
            retireSrvSlot(it->second.srvSlot, retireFence);
            textures_.erase(it);
        }
        uint32_t slot = allocSrvSlot();
        if (slot >= kMaxSrvDescriptors) {
            reclaimRetired();
            slot = allocSrvSlot();
        }
        if (slot >= kMaxSrvDescriptors) {
            trimUnusedTexturesInternal(false);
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
        const HRESULT hr = device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                             D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                             IID_PPV_ARGS(&tex));
        if (FAILED(hr)) {
            checkDeviceLost(hr);
            retireSrvSlot(slot, fenceValue_);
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

        CachedTex* ok = uploadTextureRegion(ct, src, srcRowBytes, TextureSubRect{0, 0, w, h}, cmd);
        if (!ok) {
            const uint64_t retireFence = nextFenceValue();
            retireResource(std::move(ct.res), retireFence);
            retireSrvSlot(ct.srvSlot, retireFence);
            return nullptr;
        }
        transition(cmd, ct.res.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        it = textures_.emplace(key, std::move(ct)).first;
        return &it->second;
    }

    CachedTex& existing = it->second;
    transition(cmd, existing.res.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    CachedTex* ok = uploadTextureRegion(existing, src, srcRowBytes, TextureSubRect{0, 0, w, h}, cmd);
    transition(cmd, existing.res.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    if (!ok) return nullptr;
    existing.lastUsedFrame = frameCounter_;
    return &existing;
}

CachedTex* D3D12GpuDevice::updateTextureSubRect(uint64_t key, int w, int h, DXGI_FORMAT fmt,
                                                const uint8_t* src, size_t srcRowBytes,
                                                const TextureSubRect& rect, ID3D12GraphicsCommandList* cmd) {
    if (deviceLost_ || w <= 0 || h <= 0 || !src) return nullptr;
    auto it = textures_.find(key);
    if (it == textures_.end() || it->second.width != w ||
        it->second.height != h || it->second.format != fmt) {
        return ensureTexture(key, w, h, fmt, src, srcRowBytes, true, cmd);
    }
    const bool validSub = (rect.x >= 0 && rect.y >= 0 && rect.w > 0 && rect.h > 0 &&
                           rect.x + rect.w <= w && rect.y + rect.h <= h);
    if (!validSub) {
        return ensureTexture(key, w, h, fmt, src, srcRowBytes, true, cmd);
    }
    CachedTex& existing = it->second;
    transition(cmd, existing.res.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    CachedTex* ok = uploadTextureRegion(existing, src, srcRowBytes, rect, cmd);
    transition(cmd, existing.res.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    if (!ok) return nullptr;
    existing.lastUsedFrame = frameCounter_;
    return &existing;
}

void D3D12GpuDevice::releaseTexture(uint64_t key, bool gpuIsIdle) {
    auto it = textures_.find(key);
    if (it == textures_.end()) return;
    const uint64_t retireFence = gpuIsIdle ? fenceValue_ : nextFenceValue();
    retireResource(std::move(it->second.res), retireFence);
    retireSrvSlot(it->second.srvSlot, retireFence);
    textures_.erase(it);
}

void D3D12GpuDevice::trimUnusedTexturesInternal(bool clearActiveStaging) {
    if (deviceLost_) return;
    waitForGpuIdleInternal(clearActiveStaging);
    for (auto it = textures_.begin(); it != textures_.end();) {
        const bool keep = (it->first == kWhiteTexKey) ||
                          (it->first >= kPrivateTexKeyBase) ||
                          (frameCounter_ - it->second.lastUsedFrame < 4);
        if (!keep) {
            retireResource(std::move(it->second.res), fenceValue_);
            retireSrvSlot(it->second.srvSlot, fenceValue_);
            it = textures_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = meshes3D_.begin(); it != meshes3D_.end();) {
        if (frameCounter_ - it->second.lastUsedFrame >= 4) {
            retireResource(std::move(it->second.vb), fenceValue_);
            retireResource(std::move(it->second.ib), fenceValue_);
            it = meshes3D_.erase(it);
        } else {
            ++it;
        }
    }
    reclaimRetired();
}

void D3D12GpuDevice::trimUnusedTextures() {
    trimUnusedTexturesInternal(true);
}

bool D3D12GpuDevice::createOrResizeDepthBuffer(int w, int h,
                                               ComPtr<ID3D12Resource>& depthBuf,
                                               ComPtr<ID3D12DescriptorHeap>& dsvHeap,
                                               int& curW, int& curH) {
    if (deviceLost_ || !device_) return false;
    w = std::max(1, w);
    h = std::max(1, h);
    if (depthBuf && dsvHeap && curW == w && curH == h) return true;

    if (!dsvHeap) {
        D3D12_DESCRIPTOR_HEAP_DESC dhd{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        const HRESULT hr = device_->CreateDescriptorHeap(&dhd, IID_PPV_ARGS(&dsvHeap));
        if (FAILED(hr)) {
            checkDeviceLost(hr);
            return false;
        }
    }

    if (depthBuf) {
        waitForGpuIdle();
        depthBuf.Reset();
        curW = 0;
        curH = 0;
    }

    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = static_cast<UINT64>(w);
    rd.Height = static_cast<UINT>(h);
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_D32_FLOAT;
    rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE cv{};
    cv.Format = DXGI_FORMAT_D32_FLOAT;
    cv.DepthStencil.Depth = 1.0f;
    cv.DepthStencil.Stencil = 0;

    const HRESULT hr = device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                         D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv,
                                                         IID_PPV_ARGS(&depthBuf));
    if (FAILED(hr)) {
        checkDeviceLost(hr);
        return false;
    }

    D3D12_DEPTH_STENCIL_VIEW_DESC dsvd{};
    dsvd.Format = DXGI_FORMAT_D32_FLOAT;
    dsvd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    device_->CreateDepthStencilView(depthBuf.Get(), &dsvd, dsvHeap->GetCPUDescriptorHandleForHeapStart());
    curW = w;
    curH = h;
    return true;
}

CachedMesh3D* D3D12GpuDevice::ensureMesh3D(const GpuMesh3DSubmesh& sm, ID3D12GraphicsCommandList* cmd) {
    if (deviceLost_ || sm.meshId == 0 || !sm.verts || sm.vertCount == 0 || !sm.indices || sm.indexCount == 0) {
        return nullptr;
    }
    auto it = meshes3D_.find(sm.meshId);
    if (it != meshes3D_.end() &&
        it->second.vertCount == sm.vertCount &&
        it->second.indexCount == sm.indexCount) {
        it->second.lastUsedFrame = frameCounter_;
        return &it->second;
    }
    if (it != meshes3D_.end()) {
        const uint64_t rf = nextFenceValue();
        retireResource(std::move(it->second.vb), rf);
        retireResource(std::move(it->second.ib), rf);
        meshes3D_.erase(it);
    }

    const size_t vbBytes = static_cast<size_t>(sm.vertCount) * sizeof(GpuVertex3D);
    const size_t ibBytes = static_cast<size_t>(sm.indexCount) * sizeof(uint32_t);
    UploadSlice vbStage = allocUpload(vbBytes, 16);
    UploadSlice ibStage = allocUpload(ibBytes, 16);
    if (!vbStage.valid() || !ibStage.valid()) return nullptr;
    std::memcpy(vbStage.cpuPtr, sm.verts, vbBytes);
    std::memcpy(ibStage.cpuPtr, sm.indices, ibBytes);

    auto createDefaultBuf = [&](size_t bytes, ComPtr<ID3D12Resource>& outBuf) -> bool {
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = static_cast<UINT64>(bytes);
        rd.Height = 1;
        rd.DepthOrArraySize = 1;
        rd.MipLevels = 1;
        rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        const HRESULT hr = device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                             D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                             IID_PPV_ARGS(&outBuf));
        if (FAILED(hr)) {
            checkDeviceLost(hr);
            return false;
        }
        return true;
    };

    CachedMesh3D cm{};
    if (!createDefaultBuf(vbBytes, cm.vb) || !createDefaultBuf(ibBytes, cm.ib)) return nullptr;

    cmd->CopyBufferRegion(cm.vb.Get(), 0, vbStage.resource, vbStage.offset, vbBytes);
    cmd->CopyBufferRegion(cm.ib.Get(), 0, ibStage.resource, ibStage.offset, ibBytes);
    transition(cmd, cm.vb.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    transition(cmd, cm.ib.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDEX_BUFFER);

    cm.vbView = {cm.vb->GetGPUVirtualAddress(), static_cast<UINT>(vbBytes), sizeof(GpuVertex3D)};
    cm.ibView = {cm.ib->GetGPUVirtualAddress(), static_cast<UINT>(ibBytes), DXGI_FORMAT_R32_UINT};
    cm.vertCount = sm.vertCount;
    cm.indexCount = sm.indexCount;
    cm.lastUsedFrame = frameCounter_;

    it = meshes3D_.emplace(sm.meshId, std::move(cm)).first;
    return &it->second;
}

bool D3D12GpuDevice::resolveMesh3DViews(const GpuMesh3DSubmesh& sm, ID3D12GraphicsCommandList* cmd,
                                        D3D12_VERTEX_BUFFER_VIEW& outVbv, D3D12_INDEX_BUFFER_VIEW& outIbv) {
    if (!sm.verts || sm.vertCount == 0 || !sm.indices || sm.indexCount == 0) return false;
    if (sm.meshId != 0) {
        CachedMesh3D* cached = ensureMesh3D(sm, cmd);
        if (!cached) return false;
        outVbv = cached->vbView;
        outIbv = cached->ibView;
        return true;
    }
    const size_t vbBytes = static_cast<size_t>(sm.vertCount) * sizeof(GpuVertex3D);
    const size_t ibBytes = static_cast<size_t>(sm.indexCount) * sizeof(uint32_t);
    UploadSlice vbSlice = allocUpload(vbBytes, 16);
    UploadSlice ibSlice = allocUpload(ibBytes, 16);
    if (!vbSlice.valid() || !ibSlice.valid()) return false;
    std::memcpy(vbSlice.cpuPtr, sm.verts, vbBytes);
    std::memcpy(ibSlice.cpuPtr, sm.indices, ibBytes);
    outVbv = {vbSlice.gpuAddr, static_cast<UINT>(vbBytes), sizeof(GpuVertex3D)};
    outIbv = {ibSlice.gpuAddr, static_cast<UINT>(ibBytes), DXGI_FORMAT_R32_UINT};
    return true;
}

void D3D12GpuDevice::drawMeshes2DPass(ID3D12GraphicsCommandList* cmd, float viewW, float viewH, float globalAlpha,
                                      const std::vector<GpuMesh2DCmd>& meshes, uint8_t layerPass) {
    bool boundPso = false;
    for (const auto& m : meshes) {
        if (m.layerPass != layerPass || m.vertices.empty() || m.indices.size() < 3) continue;

        uint32_t srvSlot = whiteTexSlot_;
        if (m.colorTexId != 0) {
            CachedTex* tex = (m.colorPbgra && m.colorW > 0 && m.colorH > 0)
                                 ? ensureTexture(m.colorTexId, m.colorW, m.colorH, DXGI_FORMAT_B8G8R8A8_UNORM,
                                                 m.colorPbgra, static_cast<size_t>(m.colorW) * 4, m.dynamicTexture, cmd)
                                 : findTexture(m.colorTexId);
            if (!tex) continue;
            srvSlot = tex->srvSlot;
        }

        const size_t vbBytes = m.vertices.size() * sizeof(GpuMesh2DVert);
        const size_t ibBytes = m.indices.size() * sizeof(uint16_t);
        UploadSlice vbSlice = allocUpload(vbBytes, 16);
        UploadSlice ibSlice = allocUpload(ibBytes, 16);
        UploadSlice cbSlice = allocUpload(sizeof(Mesh2DCb), 256);
        if (!vbSlice.valid() || !ibSlice.valid() || !cbSlice.valid()) break;

        std::memcpy(vbSlice.cpuPtr, m.vertices.data(), vbBytes);
        std::memcpy(ibSlice.cpuPtr, m.indices.data(), ibBytes);
        *reinterpret_cast<Mesh2DCb*>(cbSlice.cpuPtr) = Mesh2DCb{
            viewW, viewH, m.alpha, m.desaturate,
            m.sharpBilinear, m.sharpPxPerSrcX, m.sharpPxPerSrcY, globalAlpha,
            m.tintR, m.tintG, m.tintB, 0.0f
        };

        if (!boundPso) {
            cmd->SetPipelineState(psoMesh2D_.Get());
            boundPso = true;
        }
        D3D12_VERTEX_BUFFER_VIEW vbv{vbSlice.gpuAddr, static_cast<UINT>(vbBytes), sizeof(GpuMesh2DVert)};
        D3D12_INDEX_BUFFER_VIEW ibv{ibSlice.gpuAddr, static_cast<UINT>(ibBytes), DXGI_FORMAT_R16_UINT};
        cmd->IASetVertexBuffers(0, 1, &vbv);
        cmd->IASetIndexBuffer(&ibv);
        cmd->SetGraphicsRootConstantBufferView(0, cbSlice.gpuAddr);
        cmd->SetGraphicsRootDescriptorTable(2, srvGpuHandle(srvSlot));
        cmd->DrawIndexedInstanced(static_cast<UINT>(m.indices.size()), 1, 0, 0, 0);
    }
}

void D3D12GpuDevice::drawMeshes3DPass(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                                      const D3D12_CPU_DESCRIPTOR_HANDLE& dsv, float globalAlpha,
                                      const std::vector<GpuMesh3DCmd>& meshes) {
    cmd->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    cmd->OMSetRenderTargets(1, &rtv, FALSE, &dsv);

    static constexpr float kIdentity4x4[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };

    for (const auto& mc : meshes) {
        if (mc.submeshes.empty()) continue;
        UploadSlice bonesSlice = allocUpload(sizeof(Mesh3DBonesCb), 256);
        if (!bonesSlice.valid()) break;
        auto* bonesCb = reinterpret_cast<Mesh3DBonesCb*>(bonesSlice.cpuPtr);
        const uint32_t copyBones = std::min<uint32_t>(mc.boneCount, 64u);
        if (copyBones > 0) {
            std::memcpy(bonesCb->bones, mc.boneMatrices.data(), static_cast<size_t>(copyBones) * 16u * sizeof(float));
        }
        for (uint32_t bi = copyBones; bi < 64u; ++bi) {
            std::memcpy(bonesCb->bones[bi], kIdentity4x4, sizeof(kIdentity4x4));
        }
        cmd->SetGraphicsRootConstantBufferView(1, bonesSlice.gpuAddr);

        const float effGlobalAlpha = std::clamp(mc.globalAlpha * globalAlpha, 0.0f, 1.0f);
        for (const auto& sm : mc.submeshes) {
            D3D12_VERTEX_BUFFER_VIEW vbv{};
            D3D12_INDEX_BUFFER_VIEW ibv{};
            if (!resolveMesh3DViews(sm, cmd, vbv, ibv)) continue;

            auto resolveTexture = [&](uint64_t id, const uint8_t* data, int w, int h, uint32_t& slot) {
                if (id == 0) return 0.0f;
                const CachedTex* tex = data && w > 0 && h > 0
                    ? ensureTexture(id, w, h, DXGI_FORMAT_B8G8R8A8_UNORM, data,
                                    static_cast<size_t>(w) * 4, false, cmd)
                    : findTexture(id);
                if (!tex) return 0.0f;
                slot = tex->srvSlot;
                return 1.0f;
            };
            uint32_t srvSlot = whiteTexSlot_, maskSlot = whiteTexSlot_;

            Mesh3DFrameCb baseCb{};
            std::memcpy(baseCb.viewProj, mc.viewProj.data(), sizeof(baseCb.viewProj));
            std::memcpy(baseCb.model, mc.model.data(), sizeof(baseCb.model));
            baseCb.lightDir[0] = mc.lightDir[0];
            baseCb.lightDir[1] = mc.lightDir[1];
            baseCb.lightDir[2] = mc.lightDir[2];
            baseCb.lightDir[3] = 0.0f;
            baseCb.rimColor[0] = mc.rimColor[0];
            baseCb.rimColor[1] = mc.rimColor[1];
            baseCb.rimColor[2] = mc.rimColor[2];
            baseCb.rimColor[3] = 1.0f;
            std::memcpy(baseCb.baseColor, sm.baseColor, sizeof(baseCb.baseColor));
            baseCb.outlineWidth = sm.outlineWidth * mc.outlineScale;
            baseCb.metallicHint = sm.metallicHint;
            baseCb.globalAlpha = effGlobalAlpha;
            baseCb.alphaMask = sm.alphaMask ? 1.0f : 0.0f;
            baseCb.hasTex = resolveTexture(sm.baseColorTexId, sm.texRgba, sm.texW, sm.texH, srvSlot);
            baseCb.toonMaterial = static_cast<float>(sm.toonMaterial);
            baseCb.alphaCutoff = sm.alphaCutoff;
            baseCb.hasFaceSdf = resolveTexture(sm.faceSdfTexId, sm.faceSdfPixels, sm.faceSdfW, sm.faceSdfH, maskSlot);
            baseCb.faceSdfThreshold = sm.faceSdfThreshold;
            baseCb.faceSdfMirrorU = sm.faceSdfMirrorU ? 1.0f : 0.0f;

            cmd->IASetVertexBuffers(0, 1, &vbv);
            cmd->IASetIndexBuffer(&ibv);
            cmd->SetGraphicsRootDescriptorTable(2, srvGpuHandle(srvSlot));
            cmd->SetGraphicsRootDescriptorTable(3, srvGpuHandle(maskSlot));

            if (baseCb.outlineWidth > 1e-5f) {
                UploadSlice olSlice = allocUpload(sizeof(Mesh3DFrameCb), 256);
                if (!olSlice.valid()) break;
                Mesh3DFrameCb olCb = baseCb;
                olCb.isOutline = 1.0f;
                *reinterpret_cast<Mesh3DFrameCb*>(olSlice.cpuPtr) = olCb;
                cmd->SetPipelineState(psoMesh3DOutline_.Get());
                cmd->SetGraphicsRootConstantBufferView(0, olSlice.gpuAddr);
                cmd->DrawIndexedInstanced(sm.indexCount, 1, 0, 0, 0);
            }

            UploadSlice tnSlice = allocUpload(sizeof(Mesh3DFrameCb), 256);
            if (!tnSlice.valid()) break;
            baseCb.isOutline = 0.0f;
            *reinterpret_cast<Mesh3DFrameCb*>(tnSlice.cpuPtr) = baseCb;
            cmd->SetPipelineState(sm.doubleSided ? psoMesh3DToonDoubleSided_.Get() : psoMesh3DToon_.Get());
            cmd->SetGraphicsRootConstantBufferView(0, tnSlice.gpuAddr);
            cmd->DrawIndexedInstanced(sm.indexCount, 1, 0, 0, 0);
        }
    }

    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
}

// The tiny mesh layer gets four subpixel samples. Reuse the scratch resources
// across frames and retire them on the command queue when DPI or scale changes.
bool D3D12GpuDevice::ensureMeshTarget(int width, int height) {
    if (meshTarget_.res && meshTarget_.width == width && meshTarget_.height == height) return true;
    if (!meshRtvHeap_) {
        const D3D12_DESCRIPTOR_HEAP_DESC desc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        if (FAILED(device_->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&meshRtvHeap_)))) return false;
    }
    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = width;
    rd.Height = height;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE clear{};
    clear.Format = rd.Format;
    CachedTex color{};
    color.width = width;
    color.height = height;
    const HRESULT hr = device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear, IID_PPV_ARGS(&color.res));
    if (FAILED(hr)) { checkDeviceLost(hr); return false; }
    color.srvSlot = allocSrvSlot();
    if (color.srvSlot >= kMaxSrvDescriptors) return false;
    ComPtr<ID3D12Resource> depth;
    int depthW = 0, depthH = 0;
    if (!createOrResizeDepthBuffer(width, height, depth, meshDsvHeap_, depthW, depthH)) {
        freeSrvs_.push_back(color.srvSlot);
        return false;
    }
    device_->CreateRenderTargetView(color.res.Get(), nullptr, meshRtvHeap_->GetCPUDescriptorHandleForHeapStart());
    device_->CreateShaderResourceView(color.res.Get(), nullptr, srvCpuHandle(color.srvSlot));
    if (meshTarget_.res) {
        const uint64_t retireFence = nextFenceValue();
        retireSrvSlot(meshTarget_.srvSlot, retireFence);
        retireResource(std::move(meshTarget_.res), retireFence);
        retireResource(std::move(meshDepth_), retireFence);
    }
    meshTarget_ = std::move(color);
    meshDepth_ = std::move(depth);
    return true;
}

void D3D12GpuDevice::recordSceneDraws(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                                      const D3D12_CPU_DESCRIPTOR_HANDLE* dsv,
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
        UploadSlice cbSlice = allocUpload(sizeof(ShadowCb), 256);
        if (!cbSlice.valid()) break;
        *reinterpret_cast<ShadowCb*>(cbSlice.cpuPtr) = ShadowCb{
            w, h, sh.centerX, sh.centerY, 1.0f / sh.rx, 1.0f / sh.ry, sh.r, sh.g, sh.b, sh.a, gAlpha, 0.0f
        };
        cmd->SetGraphicsRootConstantBufferView(0, cbSlice.gpuAddr);
        cmd->DrawInstanced(3, 1, 0, 0);
    }

    // 2. 2D deformable meshes (behind volumetric sprites)
    if (!scene.meshes2D.empty()) {
        drawMeshes2DPass(cmd, w, h, gAlpha, scene.meshes2D, 0);
    }

    // 3. Volumetric sprites
    if (!scene.sprites.empty()) {
        cmd->SetPipelineState(psoVolumetric_.Get());
    }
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

        UploadSlice cbSlice = allocUpload(sizeof(VolumetricCb), 256);
        if (!cbSlice.valid()) break;
        auto* cb = reinterpret_cast<VolumetricCb*>(cbSlice.cpuPtr);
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
        cb->bodyMode = sp.bodyMode;
        cb->bodyWidthPad = sp.bodyWidthPad;
        if (sp.useRowWarp) {
            for (int i = 0; i < 32; ++i) {
                cb->rowWarps[i][0] = sp.rowWarps[i].dxLocal;
                cb->rowWarps[i][1] = 1.0f / std::max(0.25f, sp.rowWarps[i].scaleX);
            }
        }
        cmd->SetGraphicsRootConstantBufferView(0, cbSlice.gpuAddr);
        cmd->SetGraphicsRootDescriptorTable(2, srvGpuHandle(cTex->srvSlot));
        cmd->SetGraphicsRootDescriptorTable(3, srvGpuHandle(sTex->srvSlot));
        cmd->DrawInstanced(3, 1, 0, 0);
    }

    // 3b. True 3D SDF Raymarched Clay/Vinyl-Toy Dog
    if (scene.hasDogSdf3D && psoDogSdf3D_) {
        UploadSlice cbSlice = allocUpload(sizeof(DogSdf3DCb), 256);
        if (cbSlice.valid()) {
            auto* cb = reinterpret_cast<DogSdf3DCb*>(cbSlice.cpuPtr);
            packDogSdf3DCb(scene.dogSdf3D, w, h, gAlpha, *cb);
            cmd->SetPipelineState(psoDogSdf3D_.Get());
            cmd->SetGraphicsRootConstantBufferView(0, cbSlice.gpuAddr);
            cmd->DrawInstanced(3, 1, 0, 0);
        }
    }

    // 4. 2D deformable meshes (overlay on top of volumetric sprites / 3D dog)
    if (!scene.meshes2D.empty()) {
        drawMeshes2DPass(cmd, w, h, gAlpha, scene.meshes2D, 1);
    }

    // 5. 3D skinned meshes (outline + anime cel toon)
    if (!scene.meshes3D.empty() && dsv != nullptr) {
        if (supersampleMesh(scene.widthPx, scene.heightPx) &&
            ensureMeshTarget(2 * scene.widthPx, 2 * scene.heightPx)) {
            const auto target = meshRtvHeap_->GetCPUDescriptorHandleForHeapStart();
            const auto depth = meshDsvHeap_->GetCPUDescriptorHandleForHeapStart();
            D3D12_VIEWPORT large{0, 0, 2 * w, 2 * h, 0, 1};
            D3D12_RECT bounds{0, 0, meshTarget_.width, meshTarget_.height};
            transition(cmd, meshTarget_.res.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                       D3D12_RESOURCE_STATE_RENDER_TARGET);
            cmd->RSSetViewports(1, &large);
            cmd->RSSetScissorRects(1, &bounds);
            cmd->ClearRenderTargetView(target, clearColor, 0, nullptr);
            drawMeshes3DPass(cmd, target, depth, 1.0f, scene.meshes3D);
            transition(cmd, meshTarget_.res.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            // Bilinear filtering at pixel centers averages the four premultiplied
            // samples and composites over the existing shadows, without readback.
            recordCanvasBlit(cmd, rtv, scene.widthPx, scene.heightPx, meshTarget_, gAlpha, false);
        } else {
            drawMeshes3DPass(cmd, rtv, *dsv, gAlpha, scene.meshes3D);
        }
    }

    // 6. Particles
    if (!scene.particles.empty()) {
        cmd->SetPipelineState(psoParticle_.Get());
        for (const auto& pt : scene.particles) {
            UploadSlice cbSlice = allocUpload(sizeof(ParticleCb), 256);
            if (!cbSlice.valid()) break;
            *reinterpret_cast<ParticleCb*>(cbSlice.cpuPtr) = ParticleCb{
                w, h, pt.centerX, pt.centerY,
                pt.radius, std::cos(pt.rotation), std::sin(pt.rotation), static_cast<float>(pt.shape),
                pt.r, pt.g, pt.b, pt.a, gAlpha, 0.0f, 0.0f, 0.0f
            };
            cmd->SetGraphicsRootConstantBufferView(0, cbSlice.gpuAddr);
            cmd->DrawInstanced(3, 1, 0, 0);
        }
    }
}

void D3D12GpuDevice::recordCanvasBlit(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                                      int viewW, int viewH, const CachedTex& tex, float globalAlpha, bool clearTarget) {
    D3D12_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(viewW), static_cast<float>(viewH), 0.0f, 1.0f};
    D3D12_RECT scissor{0, 0, viewW, viewH};
    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    cmd->RSSetViewports(1, &vp);
    cmd->RSSetScissorRects(1, &scissor);
    const float clearColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (clearTarget) cmd->ClearRenderTargetView(rtv, clearColor, 0, nullptr);

    UploadSlice cbSlice = allocUpload(sizeof(BlitUiCb), 256);
    UploadSlice vbSlice = allocUpload(sizeof(ImDrawVert) * 6, 16);
    if (!cbSlice.valid() || !vbSlice.valid()) return;

    *reinterpret_cast<BlitUiCb*>(cbSlice.cpuPtr) = BlitUiCb{2.0f, -2.0f, -1.0f, 1.0f, 2.0f, globalAlpha, 0.0f, 0.0f};
    auto* verts = reinterpret_cast<ImDrawVert*>(vbSlice.cpuPtr);
    constexpr ImU32 kWhite = 0xFFFFFFFFu;
    verts[0] = ImDrawVert{ImVec2(0, 0), ImVec2(0, 0), kWhite};
    verts[1] = ImDrawVert{ImVec2(1, 0), ImVec2(1, 0), kWhite};
    verts[2] = ImDrawVert{ImVec2(1, 1), ImVec2(1, 1), kWhite};
    verts[3] = ImDrawVert{ImVec2(0, 0), ImVec2(0, 0), kWhite};
    verts[4] = ImDrawVert{ImVec2(1, 1), ImVec2(1, 1), kWhite};
    verts[5] = ImDrawVert{ImVec2(0, 1), ImVec2(0, 1), kWhite};

    D3D12_VERTEX_BUFFER_VIEW vbv{vbSlice.gpuAddr, sizeof(ImDrawVert) * 6, sizeof(ImDrawVert)};
    cmd->SetPipelineState(psoUi_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &vbv);
    cmd->SetGraphicsRootConstantBufferView(0, cbSlice.gpuAddr);
    cmd->SetGraphicsRootDescriptorTable(2, srvGpuHandle(tex.srvSlot));
    cmd->DrawInstanced(6, 1, 0, 0);
}

bool D3D12GpuDevice::recordImGuiDraws(const ImGuiDrawParams& params) {
    if (!params.cmd || !params.drawData || params.width <= 0 || params.height <= 0 || deviceLost_) {
        return false;
    }
    ID3D12GraphicsCommandList* cmd = params.cmd;
    ImDrawData* drawData = params.drawData;

    std::unordered_map<ImTextureID, std::pair<uint32_t, float>> idToSrv;
    if (drawData->Textures) {
        for (ImTextureData* tex : *drawData->Textures) {
            if (tex->Status == ImTextureStatus_WantDestroy) {
                if (tex->TexID != ImTextureID_Invalid) {
                    const uint64_t k = static_cast<uint64_t>(tex->TexID);
                    releaseTexture(k);
                    if (params.ownedTexKeys) params.ownedTexKeys->erase(k);
                    tex->SetTexID(ImTextureID_Invalid);
                }
                tex->SetStatus(ImTextureStatus_Destroyed);
                continue;
            }
            if (tex->Status == ImTextureStatus_Destroyed) continue;

            const uint64_t key = kImGuiTexKeyBase | static_cast<uint64_t>(tex->UniqueID);
            const bool isAlpha8 = (tex->Format == ImTextureFormat_Alpha8);
            const DXGI_FORMAT fmt = isAlpha8 ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
            const size_t rowBytes = static_cast<size_t>(tex->Width) * (isAlpha8 ? 1u : 4u);

            CachedTex* ct = nullptr;
            if (tex->Status == ImTextureStatus_WantCreate) {
                ct = ensureTexture(key, tex->Width, tex->Height, fmt, tex->Pixels, rowBytes, true, cmd);
            } else if (tex->Status == ImTextureStatus_WantUpdates) {
                TextureSubRect sub{tex->UpdateRect.x, tex->UpdateRect.y, tex->UpdateRect.w, tex->UpdateRect.h};
                ct = updateTextureSubRect(key, tex->Width, tex->Height, fmt, tex->Pixels, rowBytes, sub, cmd);
            } else {
                ct = findTexture(key);
                if (!ct || ct->width != tex->Width || ct->height != tex->Height || ct->format != fmt) {
                    ct = ensureTexture(key, tex->Width, tex->Height, fmt, tex->Pixels, rowBytes, true, cmd);
                }
            }
            if (!ct) return false;
            if (params.ownedTexKeys) params.ownedTexKeys->insert(key);
            tex->SetTexID(static_cast<ImTextureID>(key));
            tex->SetStatus(ImTextureStatus_OK);
            idToSrv[tex->GetTexID()] = {ct->srvSlot, isAlpha8 ? 1.0f : 0.0f};
        }
    }

    if (params.previewCanvas && params.previewCanvas->width() > 0 && params.previewCanvas->height() > 0) {
        const bool mustUpload = (params.previewRevision == 0) ||
                                !params.lastPreviewRevision ||
                                (params.previewRevision != *params.lastPreviewRevision);
        CachedTex* pt = ensureTexture(params.previewTexKey,
                                      params.previewCanvas->width(), params.previewCanvas->height(),
                                      DXGI_FORMAT_B8G8R8A8_UNORM, params.previewCanvas->data(),
                                      static_cast<size_t>(params.previewCanvas->width()) * 4,
                                      mustUpload, cmd);
        if (!pt) return false;
        if (params.lastPreviewRevision && params.previewRevision != 0) {
            *params.lastPreviewRevision = params.previewRevision;
        }
        idToSrv[static_cast<ImTextureID>(params.previewTexId)] = {pt->srvSlot, 2.0f};
    }

    const float cr = ((params.clearColorBgra >> 16) & 0xFFu) * (1.0f / 255.0f);
    const float cg = ((params.clearColorBgra >> 8) & 0xFFu) * (1.0f / 255.0f);
    const float cb = (params.clearColorBgra & 0xFFu) * (1.0f / 255.0f);
    const float ca = ((params.clearColorBgra >> 24) & 0xFFu) * (1.0f / 255.0f);
    const float clearCol[4] = {cr, cg, cb, ca};
    cmd->OMSetRenderTargets(1, &params.rtv, FALSE, nullptr);
    cmd->ClearRenderTargetView(params.rtv, clearCol, 0, nullptr);

    D3D12_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(params.width), static_cast<float>(params.height), 0.0f, 1.0f};
    cmd->RSSetViewports(1, &vp);
    cmd->SetPipelineState(psoUi_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    const float L = drawData->DisplayPos.x;
    const float R = L + drawData->DisplaySize.x;
    const float T = drawData->DisplayPos.y;
    const float B = T + drawData->DisplaySize.y;
    const float spanX = std::max(1.0f, R - L);
    const float spanY = std::max(1.0f, B - T);
    const float sx = 2.0f / spanX;
    const float sy = -2.0f / spanY;
    const float ox = -(R + L) / spanX;
    const float oy = (T + B) / spanY;

    D3D12_GPU_VIRTUAL_ADDRESS modeCbs[3]{};
    for (int m = 0; m < 3; ++m) {
        UploadSlice cbSlice = allocUpload(sizeof(BlitUiCb), 256);
        if (!cbSlice.valid()) return false;
        *reinterpret_cast<BlitUiCb*>(cbSlice.cpuPtr) = BlitUiCb{sx, sy, ox, oy, static_cast<float>(m), 1.0f, 0.0f, 0.0f};
        modeCbs[m] = cbSlice.gpuAddr;
    }

    const ImVec2 clipOff = drawData->DisplayPos;
    const ImVec2 clipScale = drawData->FramebufferScale;
    for (int n = 0; n < drawData->CmdLists.Size; ++n) {
        const ImDrawList* dl = drawData->CmdLists[n];
        if (dl->VtxBuffer.Size == 0 || dl->IdxBuffer.Size == 0) continue;
        const size_t vbBytes = static_cast<size_t>(dl->VtxBuffer.Size) * sizeof(ImDrawVert);
        const size_t ibBytes = static_cast<size_t>(dl->IdxBuffer.Size) * sizeof(ImDrawIdx);
        UploadSlice vbSlice = allocUpload(vbBytes, 16);
        UploadSlice ibSlice = allocUpload(ibBytes, 16);
        if (!vbSlice.valid() || !ibSlice.valid()) return false;
        std::memcpy(vbSlice.cpuPtr, dl->VtxBuffer.Data, vbBytes);
        std::memcpy(ibSlice.cpuPtr, dl->IdxBuffer.Data, ibBytes);

        D3D12_VERTEX_BUFFER_VIEW vbv{vbSlice.gpuAddr, static_cast<UINT>(vbBytes), sizeof(ImDrawVert)};
        D3D12_INDEX_BUFFER_VIEW ibv{ibSlice.gpuAddr, static_cast<UINT>(ibBytes),
                                    sizeof(ImDrawIdx) == 2 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT};
        cmd->IASetVertexBuffers(0, 1, &vbv);
        cmd->IASetIndexBuffer(&ibv);

        for (int ci = 0; ci < dl->CmdBuffer.Size; ++ci) {
            const ImDrawCmd& pc = dl->CmdBuffer[ci];
            if (pc.UserCallback) {
                pc.UserCallback(dl, &pc);
                continue;
            }
            LONG clipLeft = std::max<LONG>(0, static_cast<LONG>((pc.ClipRect.x - clipOff.x) * clipScale.x));
            LONG clipTop = std::max<LONG>(0, static_cast<LONG>((pc.ClipRect.y - clipOff.y) * clipScale.y));
            LONG clipRight = std::min<LONG>(params.width, static_cast<LONG>((pc.ClipRect.z - clipOff.x) * clipScale.x));
            LONG clipBottom = std::min<LONG>(params.height, static_cast<LONG>((pc.ClipRect.w - clipOff.y) * clipScale.y));
            if (clipRight <= clipLeft || clipBottom <= clipTop) continue;
            D3D12_RECT rc{clipLeft, clipTop, clipRight, clipBottom};
            cmd->RSSetScissorRects(1, &rc);

            const ImTextureID tid = pc.GetTexID();
            uint32_t srvSlot = whiteTexSlot_;
            int mode = 0;
            auto it = idToSrv.find(tid);
            if (it != idToSrv.end()) {
                srvSlot = it->second.first;
                mode = static_cast<int>(it->second.second);
            }
            cmd->SetGraphicsRootConstantBufferView(0, modeCbs[std::clamp(mode, 0, 2)]);
            cmd->SetGraphicsRootDescriptorTable(2, srvGpuHandle(srvSlot));
            cmd->DrawIndexedInstanced(pc.ElemCount, 1, pc.IdxOffset, static_cast<INT>(pc.VtxOffset), 0);
        }
    }
    return true;
}

bool D3D12GpuDevice::renderSceneToCanvasForTest(const GpuFrameScene& scene,
                                                Canvas2D& outCanvas,
                                                double* outGpuMs) {
    if (!isAvailable() || scene.widthPx <= 0 || scene.heightPx <= 0) return false;
    auto t0 = std::chrono::steady_clock::now();
    if (scene.hasDogSdf3D && !ensureDogSdf3DPipeline()) return false;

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

    const size_t rowBytes = static_cast<size_t>(scene.widthPx) * 4;
    const size_t rowPitch = alignUp(rowBytes, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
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

    ComPtr<ID3D12Resource> depthBuf;
    ComPtr<ID3D12DescriptorHeap> dsvHeap;
    int depthW = 0, depthH = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
    const D3D12_CPU_DESCRIPTOR_HANDLE* dsvPtr = nullptr;
    if (!scene.meshes3D.empty()) {
        if (!createOrResizeDepthBuffer(scene.widthPx, scene.heightPx, depthBuf, dsvHeap, depthW, depthH)) {
            return false;
        }
        dsv = dsvHeap->GetCPUDescriptorHandleForHeapStart();
        dsvPtr = &dsv;
    }

    ID3D12GraphicsCommandList* cmd = nullptr;
    if (!beginFrame(cmd)) return false;
    recordSceneDraws(cmd, rtv, dsvPtr, scene);
    transition(cmd, rt.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION srcLoc{rt.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = rb.Get();
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLoc.PlacedFootprint.Footprint = {DXGI_FORMAT_B8G8R8A8_UNORM, static_cast<UINT>(scene.widthPx),
                                        static_cast<UINT>(scene.heightPx), 1, static_cast<UINT>(rowPitch)};
    cmd->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
    if (submitFrame(true) == 0) return false;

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

bool D3D12GpuDevice::renderImGuiToCanvasForTest(ImDrawData* drawData,
                                                const Canvas2D* previewCanvas,
                                                uint64_t previewTexId,
                                                uint32_t clearColorBgra,
                                                Canvas2D& outCanvas,
                                                double* outGpuMs) {
    if (!isAvailable() || !drawData) return false;
    const int w = std::max(1, static_cast<int>(std::ceil(drawData->DisplaySize.x * drawData->FramebufferScale.x)));
    const int h = std::max(1, static_cast<int>(std::ceil(drawData->DisplaySize.y * drawData->FramebufferScale.y)));
    auto t0 = std::chrono::steady_clock::now();

    D3D12_HEAP_PROPERTIES hpDef{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = static_cast<UINT64>(w);
    rd.Height = static_cast<UINT>(h);
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE cv{};
    cv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    cv.Color[0] = ((clearColorBgra >> 16) & 0xFFu) * (1.0f / 255.0f);
    cv.Color[1] = ((clearColorBgra >> 8) & 0xFFu) * (1.0f / 255.0f);
    cv.Color[2] = (clearColorBgra & 0xFFu) * (1.0f / 255.0f);
    cv.Color[3] = ((clearColorBgra >> 24) & 0xFFu) * (1.0f / 255.0f);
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

    const size_t rowBytes = static_cast<size_t>(w) * 4;
    const size_t rowPitch = alignUp(rowBytes, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
    D3D12_HEAP_PROPERTIES hpRb{D3D12_HEAP_TYPE_READBACK};
    D3D12_RESOURCE_DESC rbDesc{};
    rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rbDesc.Width = rowPitch * static_cast<size_t>(h);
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

    const uint64_t tmpPreviewKey = allocPrivateTexKey();
    std::unordered_set<uint64_t> tmpOwned;
    ImGuiDrawParams params{};
    params.cmd = cmd;
    params.rtv = rtv;
    params.width = w;
    params.height = h;
    params.drawData = drawData;
    params.previewCanvas = previewCanvas;
    params.previewTexId = previewTexId;
    params.previewTexKey = tmpPreviewKey;
    params.previewRevision = 0;
    params.ownedTexKeys = &tmpOwned;
    params.clearColorBgra = clearColorBgra;

    const bool ok = recordImGuiDraws(params);
    if (!ok) {
        submitFrame(true);
        releaseTexture(tmpPreviewKey, true);
        for (uint64_t k : tmpOwned) releaseTexture(k, true);
        reclaimRetired();
        return false;
    }

    transition(cmd, rt.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION srcLoc{rt.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = rb.Get();
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLoc.PlacedFootprint.Footprint = {DXGI_FORMAT_B8G8R8A8_UNORM, static_cast<UINT>(w),
                                        static_cast<UINT>(h), 1, static_cast<UINT>(rowPitch)};
    cmd->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
    const uint64_t sig = submitFrame(true);
    releaseTexture(tmpPreviewKey, true);
    for (uint64_t k : tmpOwned) releaseTexture(k, true);
    reclaimRetired();
    if (sig == 0) return false;

    auto t1 = std::chrono::steady_clock::now();
    if (outGpuMs) *outGpuMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    uint8_t* mapped = nullptr;
    D3D12_RANGE rr{0, static_cast<SIZE_T>(rbDesc.Width)};
    if (FAILED(rb->Map(0, &rr, reinterpret_cast<void**>(&mapped))) || !mapped) return false;
    outCanvas.resize(w, h);
    for (int y = 0; y < h; ++y) {
        std::memcpy(outCanvas.data() + static_cast<size_t>(y) * rowBytes,
                    mapped + static_cast<size_t>(y) * rowPitch, rowBytes);
    }
    D3D12_RANGE nw{0, 0};
    rb->Unmap(0, &nw);
    return true;
}

} // namespace ac::gpu::d3d12_detail

namespace ac::gpu {

std::unique_ptr<IGpuDevice> createD3D12GpuDevice() {
    auto dev = std::make_unique<d3d12_detail::D3D12GpuDevice>();
    if (!dev->init()) return nullptr;
    return dev;
}

std::unique_ptr<IGpuDevice> createPlatformGpuDevice() {
    return createD3D12GpuDevice();
}

} // namespace ac::gpu

#endif // _WIN32
