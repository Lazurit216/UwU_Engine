#pragma once

#include "Engine/Input/InputManager.h"
#include "Engine/Logger.h"
#include <fstream>
#include <nlohmann/json.hpp>

namespace SandboxControls
{
    inline int KeyCode(const std::string& name)
    {
        if (name == "Left") return VK_LEFT;
        if (name == "Right") return VK_RIGHT;
        if (name == "Up") return VK_UP;
        if (name == "Down") return VK_DOWN;
        if (name == "Space") return VK_SPACE;
        if (name.size() == 1)
        {
            const char c = name.front();
            if (c >= 'a' && c <= 'z') return c - 'a' + 'A';
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return c;
        }
        return 0;
    }

    inline bool Load(UwU_Engine::InputManager& input, const std::filesystem::path& path)
    {
        std::ifstream file(path);
        const auto actions = nlohmann::json::parse(file, nullptr, false);
        if (!actions.is_object() || actions.empty())
        {
            UWU_ENGINE_ERROR("[Controls] Cannot read action map '{}'", path.string());
            return false;
        }
        for (const auto& [action, key] : actions.items())
        {
            const int code = key.is_string() ? KeyCode(key.get<std::string>()) : 0;
            if (action.empty() || !code)
            {
                UWU_ENGINE_ERROR("[Controls] Invalid binding for '{}' in '{}'", action, path.string());
                return false;
            }
            input.BindAction(action, { code });
        }
        UWU_ENGINE_INFO("[Controls] Loaded {} actions from '{}'", actions.size(), path.string());
        return true;
    }
}
