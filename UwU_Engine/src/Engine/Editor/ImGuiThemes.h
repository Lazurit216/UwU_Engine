#pragma once

#include "imgui.h"

#include <filesystem>
#include <string>
#include <vector>

namespace UwU_Engine
{
    class ImGuiThemes
    {
    public:
        void Load(const std::filesystem::path& directory);
        void DrawMenu();
        void ApplyPending();

    private:
        struct Theme
        {
            std::string name;
            ImGuiStyle style;
        };

        std::vector<Theme> m_themes;
        size_t m_current = 0;
        size_t m_requested = 0;
    };
}
