#pragma once

#include "Engine/Renderer/IRenderer.h"
#include "Engine/Renderer/DirectX12/DX12GeometryCache.h"
#include "Engine/Renderer/DirectX12/DX12TextureCache.h"
#include "RenderDocCapture.h"
#include "Engine/Core.h"

#include <map>
#include <tuple>


#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

namespace UwU_Engine
{

    struct DX12MaterialPipeline;
    using Microsoft::WRL::ComPtr;

    class UWU_API DX12Renderer : public IRenderer
    {
    public:
        DX12Renderer() = default;
        RenderDocCapture capture;
        ~DX12Renderer() override { Shutdown(); }

        // IRenderer interface
        bool Init(void* windowHandle, uint32_t width, uint32_t height,
            const RendererConfig& cfg = {}) override;
        bool InitShared(void* windowHandle, uint32_t width, uint32_t height,
            ID3D12Device* device, IDXGIFactory6* factory,
            bool vsync = true);

        void Shutdown()   override;
        void OnResize(uint32_t width, uint32_t height) override;

        void BeginFrame() override;
        void SetSceneLighting(const SceneLighting& lighting) override;
        void EndFrame()   override;

        uint32_t GetWidth()  const override { return m_width; }
        uint32_t GetHeight() const override { return m_height; }
        bool     IsReady()   const override { return m_ready; }

        bool IsVSyncEnabled() const override { return m_vsync; }
        void SetVSyncEnabled(bool enabled) override { m_vsync = enabled; }

        void SetClearColor(float r, float g, float b, float a = 1.0f) override
        {
            m_clearColor.f[0] = r;
            m_clearColor.f[1] = g;
            m_clearColor.f[2] = b;
            m_clearColor.f[3] = a;
        }

        void SetClearColor(DirectX::XMVECTORF32 color) {m_clearColor = color;}

        std::unique_ptr<IDrawable> CreateDrawable(const DrawableDesc& desc) override;

        // Expose raw device for game-side resource creation (geometry, textures, etc.)
        // Returns nullptr if not yet initialized.
        ID3D12Device* GetDevice()      const { return m_device.Get(); }
        ID3D12GraphicsCommandList* GetCommandList() const { return m_commandList.Get(); }
        ID3D12CommandQueue* GetCommandQueue() const { return m_commandQueue.Get(); }
        IDXGIFactory6* GetFactory()     const { return m_factory.Get(); }
        DXGI_FORMAT GetBackBufferFormat() const { return m_backBufferFormat; }
        DXGI_FORMAT GetDepthStencilFormat() const { return m_depthStencilFormat; }
        uint32_t GetSwapChainBufferCount() const { return kSwapChainBuffers; }

    private:
        friend class DX12Triangle;
        std::shared_ptr<const DX12MeshGeometry> AcquireGeometry(const MeshData& mesh);
        std::shared_ptr<const DX12Texture> AcquireTexture(const MaterialDesc& material);

        bool CreateDrawableRootSignature();
        std::shared_ptr<const DX12MaterialPipeline> AcquirePipeline(const MaterialDesc& material, D3D12_PRIMITIVE_TOPOLOGY_TYPE topology);

        //Init helpers
        bool InitSwapChainAndResources(HWND hwnd);
        bool CreateDebugLayer();
        bool CreateFactory();
        bool CreateDevice();
        bool CreateCommandObjects();   // queue + allocator + list
        bool CreateSwapChain(HWND hwnd);
        bool CreateRTVHeap();
        bool CreateDSVHeap();
        bool CreateRenderTargetViews();
        bool CreateDepthStencilBuffer();

        //Sync helpers
        bool FlushCommandQueue();      // CPU blocks until GPU finishes

        //Descriptor helpers
        D3D12_CPU_DESCRIPTOR_HANDLE CurrentBackBufferRTV() const;
        D3D12_CPU_DESCRIPTOR_HANDLE DepthStencilView()     const;
        ID3D12Resource* CurrentBackBuffer()     const;

    private:
        static constexpr uint32_t kSwapChainBuffers = 2;

        HWND                    m_hwnd = nullptr;
        uint32_t                m_width = 0;
        uint32_t                m_height = 0;
        bool                    m_ready = false;
        bool                    m_vsync = true;
        DirectX::XMVECTORF32 m_clearColor = { DirectX::Colors::Black };// { 0.1f, 0.1f, 0.15f, 1.0f };

        DXGI_FORMAT m_backBufferFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
        DXGI_FORMAT m_depthStencilFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;

        ComPtr<IDXGIFactory6>               m_factory;
        ComPtr<ID3D12Device>                m_device;
        ComPtr<ID3D12CommandQueue>          m_commandQueue;
        ComPtr<ID3D12CommandAllocator>      m_commandAllocator;
        ComPtr<ID3D12GraphicsCommandList>   m_commandList;
        ComPtr<IDXGISwapChain3>             m_swapChain;

        ComPtr<ID3D12DescriptorHeap>        m_rtvHeap;
        ComPtr<ID3D12DescriptorHeap>        m_dsvHeap;
        UINT m_rtvDescriptorSize = 0;
        UINT m_dsvDescriptorSize = 0;

        std::array<ComPtr<ID3D12Resource>, kSwapChainBuffers> m_renderTargets;
        ComPtr<ID3D12Resource>              m_depthStencilBuffer;

        // Fence for CPU-GPU sync
        ComPtr<ID3D12Fence>                 m_fence;
        uint64_t                            m_fenceValue = 0;
        HANDLE                              m_fenceEvent = nullptr;

        uint32_t                            m_backBufferIndex = 0;
        bool                                m_recordingFrame = false;
        ComPtr<ID3D12RootSignature> m_rootSignature;
        static constexpr UINT LightBufferStride = (sizeof(SceneLighting) + 255u) & ~255u;
        ComPtr<ID3D12Resource> m_lightBuffer;
        void* m_mappedLighting = nullptr;
        using PipelineKey = std::tuple<std::string, std::string, std::string, std::string,
            std::string, D3D12_PRIMITIVE_TOPOLOGY_TYPE, bool, bool, bool, std::wstring, std::filesystem::file_time_type>;
        std::map<PipelineKey, std::shared_ptr<const DX12MaterialPipeline>, std::less<>> m_pipelines;
        DX12GeometryCache                   m_geometryCache;
        DX12TextureCache                    m_textureCache;
    };

}
