#pragma once

#include "Engine/Core.h"
#include <filesystem>

struct RENDERDOC_API_1_7_0;

namespace UwU_Engine
{
    class UWU_API RenderDocCapture
    {
    public:
        void Initialize(const std::filesystem::path& executableDirectory);
        bool Available() const { return m_api != nullptr; }
        bool Busy() const;
        bool UsesLocalFiles() const { return !m_directory.empty(); }
        void Request(bool includeUI, std::string name = "Sandbox");
        void Begin(void* device, void* window);
        bool HideUI() const { return m_active && !m_includeUI; }
        void End(void* device, void* window);
        const std::string& LastPath() const { return m_lastPath; }

    private:
        RENDERDOC_API_1_7_0* m_api = nullptr;
        bool m_requested = false;
        bool m_includeUI = true;
        bool m_active = false;
        std::filesystem::path m_directory;
        std::string m_name;
        std::string m_lastPath;
    };
}
