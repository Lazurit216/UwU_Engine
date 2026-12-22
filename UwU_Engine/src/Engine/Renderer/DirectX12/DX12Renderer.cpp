// Engine/Renderer/DirectX12/DX12Renderer.cpp
#include "uwupch.h"
#include "DX12Renderer.h"
#include "d3dx12.h"
#include "DX12PipelineState.h"
#include "Engine/Assets/DX12Apps/DX12Triangle.h"
#include "Engine/Renderer/IDrawable.h"
#include "Engine/Profiling.h"

#define CHECK_HR(expr)                                                      \
    do {                                                                    \
        HRESULT _hr = (expr);                                               \
        if (FAILED(_hr)) {                                                  \
            UWU_ENGINE_ERROR("[DX12] {} failed, hr={:#x}",                 \
                             #expr, (unsigned)_hr);                         \
            return false;                                                   \
        }                                                                   \
    } while(0)

namespace UwU_Engine
{
    static std::string NarrowAscii(const std::wstring& value)
    {
        std::string result;
        result.reserve(value.size());
        for (wchar_t ch : value)
            result.push_back(ch >= 0 && ch <= 0x7f ? static_cast<char>(ch) : '?');
        return result;
    }

    // Public

    bool DX12Renderer::Init(void* windowHandle, uint32_t width, uint32_t height,
        const RendererConfig& cfg)
    {
        m_hwnd = static_cast<HWND>(windowHandle);
        m_width = width;
        m_height = height;
        m_vsync = cfg.vsync;

        UWU_ENGINE_INFO("[DX12] Init {}x{}", width, height);

#ifdef _DEBUG
        if (cfg.debugLayer)
            if (!CreateDebugLayer())
                UWU_ENGINE_WARN("[DX12] Debug layer unavailable");
#endif

        if (!CreateFactory()) return false;
        if (!CreateDevice())  return false;

        return InitSwapChainAndResources(m_hwnd);
    }

    bool DX12Renderer::InitShared(void* windowHandle, uint32_t width, uint32_t height,
        ID3D12Device* device, IDXGIFactory6* factory,
        bool vsync)
    {
        if (!device || !factory)
        {
            UWU_ENGINE_ERROR("[DX12] InitShared: null device or factory");
            return false;
        }

        m_hwnd = static_cast<HWND>(windowHandle);
        m_width = width;
        m_height = height;
        m_vsync = vsync;

        m_device = device;
        m_factory = factory;

        m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        m_dsvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

        UWU_ENGINE_INFO("[DX12] InitShared {}x{} (shared device)", width, height);
        return InitSwapChainAndResources(m_hwnd);
    }

    bool DX12Renderer::InitSwapChainAndResources(HWND hwnd)
    {
        if (!CreateDrawableRootSignature()) return false;
        // The second slot keeps wireframe/debug lines independent of scene lights.
        const auto upload = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
        const auto buffer = CD3DX12_RESOURCE_DESC::Buffer(2 * LightBufferStride);
        CHECK_HR(m_device->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_lightBuffer)));
        const D3D12_RANGE noRead{ 0, 0 };
        CHECK_HR(m_lightBuffer->Map(0, &noRead, &m_mappedLighting));
        std::memset(m_mappedLighting, 0, 2 * LightBufferStride);
        if (!CreateCommandObjects())     return false;
        if (!CreateSwapChain(hwnd))      return false;
        if (!CreateRTVHeap())            return false;
        if (!CreateDSVHeap())            return false;
        if (!CreateRenderTargetViews())  return false;
        if (!CreateDepthStencilBuffer()) return false;

        m_ready = true;
        UWU_ENGINE_INFO("[DX12] Renderer ready");
        return true;
    }


    void DX12Renderer::Shutdown()
    {
        if (!m_factory && !m_device) return;
        if (m_commandQueue && m_fence && m_fenceEvent)
            FlushCommandQueue();

        m_recordingFrame = false;
        if (m_fenceEvent) { CloseHandle(m_fenceEvent); m_fenceEvent = nullptr; }

        for (auto& rt : m_renderTargets) rt.Reset();
        m_depthStencilBuffer.Reset();
        m_rtvHeap.Reset();
        m_dsvHeap.Reset();
        m_swapChain.Reset();
        m_commandList.Reset();
        m_pipelines.clear();
        m_rootSignature.Reset();
        if (m_mappedLighting) m_lightBuffer->Unmap(0, nullptr);
        m_mappedLighting = nullptr;
        m_lightBuffer.Reset();
        m_geometryCache.Clear();
        m_textureCache.Clear();
        m_commandAllocator.Reset();
        m_commandQueue.Reset();
        m_fence.Reset();

        m_device.Reset();
        m_factory.Reset();
        m_fenceValue = 0;
        m_ready = false;
        UWU_ENGINE_INFO("[DX12] Renderer shut down");
    }

    void DX12Renderer::OnResize(uint32_t width, uint32_t height)
    {
        if (!m_ready || width == 0 || height == 0) return;
        UWU_ENGINE_INFO("[DX12] Resize -> {}x{}", width, height);

        if (!FlushCommandQueue())
        {
            m_ready = false;
            return;
        }

        for (auto& rt : m_renderTargets) rt.Reset();
        m_depthStencilBuffer.Reset();

        HRESULT hr = m_swapChain->ResizeBuffers(
            kSwapChainBuffers, width, height,
            m_backBufferFormat, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);

        if (FAILED(hr))
        {
            m_ready = false;
            UWU_ENGINE_ERROR("[DX12] ResizeBuffers failed hr={:#x}", (unsigned)hr);
            return;
        }

        m_backBufferIndex = 0;
        m_width = width;
        m_height = height;
        m_ready = CreateRenderTargetViews() && CreateDepthStencilBuffer();
    }

    void DX12Renderer::BeginFrame()
    {
        UWU_PROFILE_ZONE("DX12 begin frame");
        if (!m_ready)
            return;
        if (FAILED(m_commandAllocator->Reset()) || FAILED(m_commandList->Reset(m_commandAllocator.Get(), nullptr)))
        {
            UWU_ENGINE_ERROR("[DX12] Could not begin recording frame");
            m_ready = false;
            return;
        }
        m_recordingFrame = true;

        auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            CurrentBackBuffer(),
            D3D12_RESOURCE_STATE_PRESENT,
            D3D12_RESOURCE_STATE_RENDER_TARGET);
        m_commandList->ResourceBarrier(1, &barrier);

        D3D12_VIEWPORT vp{ 0, 0,
            static_cast<float>(m_width), static_cast<float>(m_height), 0.f, 1.f };
        D3D12_RECT scissor{ 0, 0,
            static_cast<LONG>(m_width), static_cast<LONG>(m_height) };

        m_commandList->RSSetViewports(1, &vp);
        m_commandList->RSSetScissorRects(1, &scissor);

        auto rtv = CurrentBackBufferRTV();
        auto dsv = DepthStencilView();
        m_commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        m_commandList->ClearRenderTargetView(rtv, m_clearColor, 0, nullptr);
        m_commandList->ClearDepthStencilView(dsv,
            D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.f, 0, 0, nullptr);
    }

    void DX12Renderer::EndFrame()
    {
        UWU_PROFILE_ZONE("DX12 end frame");
        if (!m_recordingFrame)
            return;

        m_recordingFrame = false;
        auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            CurrentBackBuffer(),
            D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_PRESENT);
        m_commandList->ResourceBarrier(1, &barrier);
        if (FAILED(m_commandList->Close()))
        {
            UWU_ENGINE_ERROR("[DX12] Could not close recorded frame");
            m_ready = false;
            return;
        }

        ID3D12CommandList* lists[] = { m_commandList.Get() };
        {
            UWU_PROFILE_ZONE("DX12 submit");
            m_commandQueue->ExecuteCommandLists(1, lists);
        }

        {
            UWU_PROFILE_ZONE("DX12 Present");
            m_swapChain->Present(m_vsync ? 1 : 0, 0);
        }

        if (!FlushCommandQueue())
        {
            m_ready = false;
            return;
        }

        m_geometryCache.CollectAfterCompletedFrame();
        m_textureCache.CollectAfterCompletedFrame();
        std::erase_if(m_pipelines, [](const auto& entry) { return entry.second.use_count() == 1; });
        m_backBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
    }

    void DX12Renderer::SetSceneLighting(const SceneLighting& lighting)
    {
        // EndFrame waits for the GPU before this renderer can reuse the upload buffer.
        if (m_recordingFrame)
            std::memcpy(m_mappedLighting, &lighting, sizeof(lighting));
    }

    bool DX12Renderer::CreateDrawableRootSignature()
    {
        CD3DX12_DESCRIPTOR_RANGE textureTable;
        textureTable.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0);

        // 28 transform + 32 material + 1 texture table + 2 scene CBV = 63 DWORDs.
        CD3DX12_ROOT_PARAMETER params[4];
        params[2].InitAsConstants(32, 1, 0, D3D12_SHADER_VISIBILITY_PIXEL);
        params[0].InitAsConstants(28, 0, 0, D3D12_SHADER_VISIBILITY_VERTEX);
        params[1].InitAsDescriptorTable(1, &textureTable, D3D12_SHADER_VISIBILITY_PIXEL);
        params[3].InitAsConstantBufferView(2, 0, D3D12_SHADER_VISIBILITY_PIXEL);

        CD3DX12_STATIC_SAMPLER_DESC sampler(
            0,
            D3D12_FILTER_MIN_MAG_MIP_LINEAR,
            D3D12_TEXTURE_ADDRESS_MODE_WRAP,
            D3D12_TEXTURE_ADDRESS_MODE_WRAP,
            D3D12_TEXTURE_ADDRESS_MODE_WRAP);

        CD3DX12_ROOT_SIGNATURE_DESC desc(4, params, 1, &sampler,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);

        ComPtr<ID3DBlob> serialized, errors;
        HRESULT hr = D3D12SerializeRootSignature(
            &desc, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &errors);

        if (FAILED(hr))
        {
            if (errors) UWU_ENGINE_ERROR("[DX12] Root sig: {}",
                (char*)errors->GetBufferPointer());
            return false;
        }
        hr = m_device->CreateRootSignature(0, serialized->GetBufferPointer(),
            serialized->GetBufferSize(), IID_PPV_ARGS(&m_rootSignature));
        if (FAILED(hr)) { UWU_ENGINE_ERROR("[DX12] CreateRootSignature failed"); return false; }
        return true;
    }

    std::shared_ptr<const DX12MaterialPipeline> DX12Renderer::AcquirePipeline(
        const MaterialDesc& material, D3D12_PRIMITIVE_TOPOLOGY_TYPE topology)
    {
        // Compare the actual shader inputs. Materials with different textures can share a PSO.
        const bool fromSource = !material.shaderSourceCode.empty();
        const std::wstring file = fromSource ? std::wstring{} : material.shaderPath;
        std::error_code fileError;
        const auto stamp = fromSource ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(file, fileError);
        const auto key = std::tie(material.shaderSourceCode, material.vertexEntry, material.vertexProfile,
            material.pixelEntry, material.pixelProfile, topology, material.alphaBlend, material.depthTest, material.depthWrite, file, stamp);
        const auto cached = m_pipelines.find(key);
        if (cached != m_pipelines.end())
            return cached->second;

        UWU_PROFILE_ZONE("DX12 build drawable pipeline");
        DX12Shader vs, ps;
        if (fromSource)
        {
            if (!vs.CompileFromString(material.shaderSourceCode, material.vertexEntry, material.vertexProfile)
                || !ps.CompileFromString(material.shaderSourceCode, material.pixelEntry, material.pixelProfile))
            {
                UWU_ENGINE_ERROR("Cannot compile material shader '{}'", std::filesystem::path(material.shaderPath).string());
                return nullptr;
            }
        }
        else if (!vs.CompileFromFile(material.shaderPath, material.vertexEntry, material.vertexProfile)
            || !ps.CompileFromFile(material.shaderPath, material.pixelEntry, material.pixelProfile))
            return nullptr;

        auto result = std::make_shared<DX12MaterialPipeline>();
        if (!ps.ReflectMaterial(result->layout))
        {
            UWU_ENGINE_ERROR("Invalid pixel shader material layout in '{}'", std::filesystem::path(material.shaderPath).string());
            return nullptr;
        }
        DX12PipelineState pipeline;
        if (!pipeline.Build(m_device.Get(), m_rootSignature.Get(), vs, ps,
            DX12MeshGeometry::GetInputLayout(), topology, material))
            return nullptr;

        result->state = std::move(pipeline.PSO);
        m_pipelines.emplace(key, result);
        UWU_PROFILE_PLOT("Cached material PSOs", static_cast<int64_t>(m_pipelines.size()));
        return result;
    }

    std::shared_ptr<const DX12MeshGeometry> DX12Renderer::AcquireGeometry(const MeshData& mesh)
    {
        return m_geometryCache.Acquire(m_device.Get(), mesh);
    }

    std::shared_ptr<const DX12Texture> DX12Renderer::AcquireTexture(const MaterialDesc& material)
    {
        if (!m_recordingFrame)
        {
            UWU_ENGINE_ERROR("[DX12] Texture acquisition requires an open frame");
            return nullptr;
        }

        return m_textureCache.Acquire(*m_device.Get(), *m_commandList.Get(), material);
    }

    std::unique_ptr<IDrawable> DX12Renderer::CreateDrawable(const DrawableDesc& desc)
    {
        if (desc.mesh.primitive != PrimitiveType::Line
            && desc.mesh.primitive != PrimitiveType::Triangle
            && desc.mesh.primitive != PrimitiveType::Quad
            && desc.mesh.primitive != PrimitiveType::Cube
            && desc.mesh.primitive != PrimitiveType::Box
            && desc.mesh.primitive != PrimitiveType::Sphere
            && desc.mesh.primitive != PrimitiveType::Plane
            && desc.mesh.primitive != PrimitiveType::CustomMesh)
        {
            UWU_ENGINE_WARN("[DX12] CreateDrawable: unsupported primitive type");
            return nullptr;
        }

        auto triangle = std::make_unique<DX12Triangle>();
        if (!triangle->Init(this, desc))
            return nullptr;
        return triangle;
    }

    // Private init

    bool DX12Renderer::CreateDebugLayer()
    {
        ComPtr<ID3D12Debug> debug;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
        {
            debug->EnableDebugLayer();
            UWU_ENGINE_INFO("[DX12] Debug layer enabled");
            return true;
        }
        return false;
    }

    bool DX12Renderer::CreateFactory()
    {
        UINT flags = 0;
#ifdef _DEBUG
        flags = DXGI_CREATE_FACTORY_DEBUG;
#endif
        HRESULT hr = CreateDXGIFactory2(flags, IID_PPV_ARGS(&m_factory));
#ifdef _DEBUG
        if (FAILED(hr) && flags != 0)
        {
            UWU_ENGINE_WARN("[DX12] Debug DXGI factory unavailable, retrying without debug flag");
            flags = 0;
            hr = CreateDXGIFactory2(flags, IID_PPV_ARGS(&m_factory));
        }
#endif
        if (FAILED(hr))
        {
            UWU_ENGINE_ERROR("[DX12] CreateDXGIFactory2 failed, hr={:#x}", (unsigned)hr);
            return false;
        }

        UWU_ENGINE_INFO("[DX12] DXGI factory created");
        return true;
    }

    bool DX12Renderer::CreateDevice()
    {
        ComPtr<IDXGIAdapter1> adapter;
        bool found = false;

        for (UINT i = 0;
            m_factory->EnumAdapterByGpuPreference(i,
                DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                IID_PPV_ARGS(&adapter)) != DXGI_ERROR_NOT_FOUND;
            ++i)
        {
            DXGI_ADAPTER_DESC1 desc;
            adapter->GetDesc1(&desc);
            if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;

            if (SUCCEEDED(D3D12CreateDevice(adapter.Get(),
                D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device))))
            {
                std::wstring ws(desc.Description);
                UWU_ENGINE_INFO("[DX12] Adapter: {}", NarrowAscii(ws));
                found = true;
                break;
            }
        }

        if (!found)
        {
            UWU_ENGINE_WARN("[DX12] No hardware adapter, using WARP");
            ComPtr<IDXGIAdapter> warp;
            CHECK_HR(m_factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
            CHECK_HR(D3D12CreateDevice(warp.Get(),
                D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device)));
        }

        m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        m_dsvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        return true;
    }

    bool DX12Renderer::CreateCommandObjects()
    {
        D3D12_COMMAND_QUEUE_DESC qDesc{};
        qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        qDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
        CHECK_HR(m_device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&m_commandQueue)));

        CHECK_HR(m_device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_commandAllocator)));

        CHECK_HR(m_device->CreateCommandList(0,
            D3D12_COMMAND_LIST_TYPE_DIRECT,
            m_commandAllocator.Get(), nullptr,
            IID_PPV_ARGS(&m_commandList)));
        m_commandList->Close();

        CHECK_HR(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)));
        m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!m_fenceEvent) { UWU_ENGINE_ERROR("[DX12] CreateEvent failed"); return false; }

        UWU_ENGINE_INFO("[DX12] Command objects created");
        return true;
    }

    bool DX12Renderer::CreateSwapChain(HWND hwnd)
    {
        m_swapChain.Reset();

        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.BufferCount = kSwapChainBuffers;
        sd.Width = m_width;
        sd.Height = m_height;
        sd.Format = m_backBufferFormat;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        sd.SampleDesc = { 1, 0 };

        ComPtr<IDXGISwapChain1> sc1;
        CHECK_HR(m_factory->CreateSwapChainForHwnd(
            m_commandQueue.Get(), hwnd, &sd, nullptr, nullptr, &sc1));
        CHECK_HR(sc1.As(&m_swapChain));

        m_factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
        m_backBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
        UWU_ENGINE_INFO("[DX12] Swap chain created ({} buffers)", kSwapChainBuffers);
        return true;
    }

    bool DX12Renderer::CreateRTVHeap()
    {
        D3D12_DESCRIPTOR_HEAP_DESC d{};
        d.NumDescriptors = kSwapChainBuffers;
        d.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        d.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        CHECK_HR(m_device->CreateDescriptorHeap(&d, IID_PPV_ARGS(&m_rtvHeap)));
        return true;
    }

    bool DX12Renderer::CreateDSVHeap()
    {
        D3D12_DESCRIPTOR_HEAP_DESC d{};
        d.NumDescriptors = 1;
        d.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        d.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        CHECK_HR(m_device->CreateDescriptorHeap(&d, IID_PPV_ARGS(&m_dsvHeap)));
        return true;
    }

    bool DX12Renderer::CreateRenderTargetViews()
    {
        CD3DX12_CPU_DESCRIPTOR_HANDLE h(m_rtvHeap->GetCPUDescriptorHandleForHeapStart());
        for (uint32_t i = 0; i < kSwapChainBuffers; ++i)
        {
            CHECK_HR(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i])));
            m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, h);
            h.Offset(1, m_rtvDescriptorSize);
        }
        return true;
    }

    bool DX12Renderer::CreateDepthStencilBuffer()
    {
        D3D12_RESOURCE_DESC dd{};
        dd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        dd.Width = m_width;
        dd.Height = m_height;
        dd.DepthOrArraySize = 1;
        dd.MipLevels = 1;
        dd.Format = m_depthStencilFormat;
        dd.SampleDesc = { 1, 0 };
        dd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

        D3D12_CLEAR_VALUE cv{};
        cv.Format = m_depthStencilFormat;
        cv.DepthStencil.Depth = 1.f;
        cv.DepthStencil.Stencil = 0;

        auto hp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
        CHECK_HR(m_device->CreateCommittedResource(
            &hp, D3D12_HEAP_FLAG_NONE, &dd,
            D3D12_RESOURCE_STATE_DEPTH_WRITE,
            &cv, IID_PPV_ARGS(&m_depthStencilBuffer)));

        m_device->CreateDepthStencilView(
            m_depthStencilBuffer.Get(), nullptr, DepthStencilView());

        UWU_ENGINE_INFO("[DX12] Depth-stencil buffer created");
        return true;
    }

    // Private sync

    bool DX12Renderer::FlushCommandQueue()
    {
        UWU_PROFILE_ZONE("DX12 fence wait");
        ++m_fenceValue;
        const HRESULT signal = m_commandQueue->Signal(m_fence.Get(), m_fenceValue);
        if (FAILED(signal))
        {
            UWU_ENGINE_ERROR("[DX12] Could not signal frame fence, hr={:#x}", static_cast<unsigned>(signal));
            return false;
        }

        uint64_t completed = m_fence->GetCompletedValue();
        if (completed < m_fenceValue)
        {
            if (FAILED(m_fence->SetEventOnCompletion(m_fenceValue, m_fenceEvent))
                || WaitForSingleObject(m_fenceEvent, INFINITE) != WAIT_OBJECT_0)
            {
                UWU_ENGINE_ERROR("[DX12] Could not wait for the frame fence");
                return false;
            }
            completed = m_fence->GetCompletedValue();
        }

        if (completed == UINT64_MAX)
        {
            UWU_ENGINE_ERROR("[DX12] Device lost while waiting for the frame fence");
            return false;
        }
        return completed >= m_fenceValue;
    }

    // Private descriptor handles

    D3D12_CPU_DESCRIPTOR_HANDLE DX12Renderer::CurrentBackBufferRTV() const
    {
        return CD3DX12_CPU_DESCRIPTOR_HANDLE(
            m_rtvHeap->GetCPUDescriptorHandleForHeapStart(),
            static_cast<INT>(m_backBufferIndex),
            m_rtvDescriptorSize);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE DX12Renderer::DepthStencilView() const
    {
        return m_dsvHeap->GetCPUDescriptorHandleForHeapStart();
    }

    ID3D12Resource* DX12Renderer::CurrentBackBuffer() const
    {
        return m_renderTargets[m_backBufferIndex].Get();
    }
}
