#include "uwupch.h"
#include "RenderDocCapture.h"
#include "RenderDocCapturePath.h"
#include <RenderDoc/renderdoc_app.h>

namespace UwU_Engine
{
    void RenderDocCapture::Initialize(const std::filesystem::path& executableDirectory)
    {
        // An injected module belongs to RenderDoc. Locally loaded hooks must also
        // stay resident until process exit, including during DX12 teardown.
        HMODULE module = GetModuleHandleW(L"renderdoc.dll");
        const bool injected = module != nullptr;
        if (!module)
            module = LoadLibraryW((executableDirectory / L"renderdoc.dll").c_str());
        if (!module)
        {
            UWU_ENGINE_INFO("[RenderDoc] Local DLL unavailable (Win32 {})", GetLastError());
            return;
        }

        auto getAPI = reinterpret_cast<pRENDERDOC_GetAPI>(GetProcAddress(module, "RENDERDOC_GetAPI"));
        void* api = nullptr;
        // All functions used below are present from 1.0.0 onward.
        if (!getAPI || (!getAPI(eRENDERDOC_API_Version_1_7_0, &api)
            && !getAPI(eRENDERDOC_API_Version_1_0_0, &api)) || !api)
        {
            UWU_ENGINE_WARN("[RenderDoc] Incompatible or missing RENDERDOC_GetAPI");
            return;
        }
        m_api = static_cast<RENDERDOC_API_1_7_0*>(api);
        int major, minor, patch;
        m_api->GetAPIVersion(&major, &minor, &patch);
        UWU_ENGINE_INFO("[RenderDoc] {} API {}.{}.{}", injected ? "Attached" : "Local", major, minor, patch);
        if (!injected)
        {
            m_api->MaskOverlayBits(0, 0);
            m_api->SetCaptureKeys(nullptr, 0);
            m_directory = executableDirectory / L"Captures";
        }
    }

    bool RenderDocCapture::Busy() const
    {
        return m_requested || m_active || (m_api && m_api->IsFrameCapturing());
    }

    void RenderDocCapture::Request(bool includeUI, std::string name)
    {
        if (!m_api || Busy()) return;
        m_includeUI = includeUI;
        m_name = std::move(name);
        m_requested = true;
    }

    void RenderDocCapture::Begin(void* device, void* window)
    {
        if (!m_requested) return;
        m_requested = false;
        m_lastPath.clear();
        if (m_api->IsFrameCapturing()) return;
        if (UsesLocalFiles())
        {
            std::error_code error;
            std::filesystem::create_directories(m_directory, error);
            if (error)
            {
                UWU_ENGINE_ERROR("[RenderDoc] Cannot create Captures directory: {}", error.message());
                return;
            }
            const auto pattern = CapturePathTemplate(m_directory, m_name, std::chrono::system_clock::now(), error);
            if (error)
            {
                UWU_ENGINE_ERROR("[RenderDoc] Cannot prepare capture path: {}", error.message());
                return;
            }
            m_api->SetCaptureFilePathTemplate(reinterpret_cast<const char*>(pattern.c_str()));
        }
        m_api->StartFrameCapture(device, window);
        m_active = m_api->IsFrameCapturing() != 0;
        if (!m_active) UWU_ENGINE_WARN("[RenderDoc] Could not start capture");
    }

    void RenderDocCapture::End(void* device, void* window)
    {
        if (!m_active) return;
        m_active = false;
        const auto index = m_api->GetNumCaptures();
        uint32_t length = 0;
        if (m_api->EndFrameCapture(device, window)
            && m_api->GetCapture(index, nullptr, &length, nullptr) && length > 1)
        {
            std::vector<char> path(length);
            if (m_api->GetCapture(index, path.data(), &length, nullptr))
            {
                m_lastPath = path.data();
                UWU_ENGINE_INFO("[RenderDoc] Saved {}", m_lastPath);
                return;
            }
        }
        UWU_ENGINE_WARN("[RenderDoc] Could not save capture or retrieve its path");
    }
}
