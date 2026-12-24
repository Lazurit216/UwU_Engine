#include "uwupch.h"
#include "Engine/Editor/ImGuiLayer.h"
#include "Engine/Editor/ImGuiThemes.h"

#include "Engine/Renderer/DirectX12/DX12Renderer.h"

#include "imgui.h"
#include "imgui_impl_dx12.h"
#include "imgui_impl_win32.h"
#include "ImGuizmo.h"

namespace UwU_Engine
{
    namespace
    {
        constexpr uint32_t kImGuiSrvDescriptorCount = 64;
    }

    struct ImGuiLayer::Data
    {
        ImGuiThemes themes;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> srvHeap;
        UINT descriptorSize = 0;
        uint32_t nextDescriptorIndex = 0;
        std::vector<uint32_t> freeDescriptorIndices;
        bool contextCreated = false;
        bool win32Initialized = false;
        bool dx12Initialized = false;
    };

    void ImGuiLayer::AllocateSrvDescriptor(
        ImGui_ImplDX12_InitInfo* info,
        D3D12_CPU_DESCRIPTOR_HANDLE* outCpuHandle,
        D3D12_GPU_DESCRIPTOR_HANDLE* outGpuHandle)
    {
        auto* data = static_cast<ImGuiLayer::Data*>(info->UserData);
        uint32_t descriptorIndex = 0;

        if (!data->freeDescriptorIndices.empty())
        {
            descriptorIndex = data->freeDescriptorIndices.back();
            data->freeDescriptorIndices.pop_back();
        }
        else
        {
            descriptorIndex = data->nextDescriptorIndex++;
        }

        if (descriptorIndex >= kImGuiSrvDescriptorCount)
        {
            UWU_ENGINE_ERROR("[ImGui] SRV descriptor heap is full");
            *outCpuHandle = {};
            *outGpuHandle = {};
            return;
        }

        *outCpuHandle = data->srvHeap->GetCPUDescriptorHandleForHeapStart();
        outCpuHandle->ptr += static_cast<SIZE_T>(descriptorIndex) * data->descriptorSize;

        *outGpuHandle = data->srvHeap->GetGPUDescriptorHandleForHeapStart();
        outGpuHandle->ptr += static_cast<UINT64>(descriptorIndex) * data->descriptorSize;
    }

    void ImGuiLayer::FreeSrvDescriptor(
        ImGui_ImplDX12_InitInfo* info,
        D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle,
        D3D12_GPU_DESCRIPTOR_HANDLE)
    {
        auto* data = static_cast<ImGuiLayer::Data*>(info->UserData);
        const auto heapStart = data->srvHeap->GetCPUDescriptorHandleForHeapStart().ptr;
        const auto descriptorIndex = static_cast<uint32_t>((cpuHandle.ptr - heapStart) / data->descriptorSize);
        if (descriptorIndex < kImGuiSrvDescriptorCount)
            data->freeDescriptorIndices.push_back(descriptorIndex);
    }

    ImGuiLayer::ImGuiLayer() = default;

    ImGuiLayer::~ImGuiLayer()
    {
        Shutdown();
    }

    bool ImGuiLayer::Init(void* windowHandle, DX12Renderer& renderer, const std::filesystem::path& themesDirectory)
    {
        if (m_ready)
            return true;

        if (!windowHandle || !renderer.GetDevice() || !renderer.GetCommandList())
        {
            UWU_ENGINE_ERROR("[ImGui] Init failed: invalid window or renderer");
            return false;
        }

        m_data = std::make_unique<Data>();

        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heapDesc.NumDescriptors = kImGuiSrvDescriptorCount;
        heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

        HRESULT hr = renderer.GetDevice()->CreateDescriptorHeap(
            &heapDesc,
            IID_PPV_ARGS(&m_data->srvHeap));
        if (FAILED(hr))
        {
            UWU_ENGINE_ERROR("[ImGui] Failed to create SRV descriptor heap");
            Shutdown();
            return false;
        }
        m_data->descriptorSize = renderer.GetDevice()->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        m_data->contextCreated = true;
        ImGuizmo::SetImGuiContext(ImGui::GetCurrentContext());

        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        io.ConfigDragClickToInputText = true;
        // Keep the editor font and supply its missing glyphs for asset names.
        io.Fonts->AddFontDefault();
        wchar_t windowsDirectory[MAX_PATH]{};
        const UINT length = GetWindowsDirectoryW(windowsDirectory, MAX_PATH);
        if (length && length < MAX_PATH)
        {
            const auto fontPath = std::filesystem::path(windowsDirectory) / L"Fonts" / L"segoeui.ttf";
            std::error_code error;
            if (std::filesystem::is_regular_file(fontPath, error))
            {
                ImFontConfig fallback;
                fallback.MergeMode = true;
                io.Fonts->AddFontFromFileTTF(fontPath.string().c_str(), 13.0f, &fallback);
            }
        }

        m_data->themes.Load(themesDirectory.empty() ? std::filesystem::path("Assets/EditorThemes") : themesDirectory);

        if (!ImGui_ImplWin32_Init(windowHandle))
        {
            UWU_ENGINE_ERROR("[ImGui] Win32 backend init failed");
            Shutdown();
            return false;
        }
        m_data->win32Initialized = true;

        ImGui_ImplDX12_InitInfo initInfo{};
        initInfo.Device = renderer.GetDevice();
        initInfo.CommandQueue = renderer.GetCommandQueue();
        initInfo.NumFramesInFlight = static_cast<int>(renderer.GetSwapChainBufferCount());
        initInfo.RTVFormat = renderer.GetBackBufferFormat();
        initInfo.DSVFormat = renderer.GetDepthStencilFormat();
        initInfo.SrvDescriptorHeap = m_data->srvHeap.Get();
        initInfo.SrvDescriptorAllocFn = AllocateSrvDescriptor;
        initInfo.SrvDescriptorFreeFn = FreeSrvDescriptor;
        initInfo.UserData = m_data.get();

        const bool dx12Ok = ImGui_ImplDX12_Init(&initInfo);

        if (!dx12Ok)
        {
            UWU_ENGINE_ERROR("[ImGui] DX12 backend init failed");
            Shutdown();
            return false;
        }
        m_data->dx12Initialized = true;

        m_ready = true;
        UWU_ENGINE_INFO("[ImGui] Layer initialized");
        return true;
    }

    void ImGuiLayer::Shutdown()
    {
        if (!m_data)
            return;

        if (m_data->dx12Initialized)
            ImGui_ImplDX12_Shutdown();
        if (m_data->win32Initialized)
            ImGui_ImplWin32_Shutdown();
        if (m_data->contextCreated)
            ImGui::DestroyContext();

        m_data.reset();
        m_ready = false;
    }

    void ImGuiLayer::BeginFrame()
    {
        if (!m_ready)
            return;

        m_data->themes.ApplyPending();
        ImGui_ImplDX12_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        ImGuizmo::BeginFrame();
    }

    void ImGuiLayer::EndFrame(DX12Renderer& renderer)
    {
        if (!m_ready)
            return;

        ImGui::Render();
        if (renderer.capture.HideUI()) return;

        ID3D12DescriptorHeap* heaps[] = { m_data->srvHeap.Get() };
        renderer.GetCommandList()->SetDescriptorHeaps(1, heaps);
        ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), renderer.GetCommandList());
    }

    void ImGuiLayer::DrawThemeMenu()
    {
        if (m_ready)
            m_data->themes.DrawMenu();
    }
}
