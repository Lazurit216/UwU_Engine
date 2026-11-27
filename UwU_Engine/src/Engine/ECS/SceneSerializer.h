#pragma once

#include "Engine/Core.h"
#include "Engine/ECS/World.h"
#include "Engine/Resources/ResourceTypes.h"

namespace UwU_Engine
{
    class UWU_API SceneSerializer
    {
    public:
        bool Save(World& world, const std::string& filePath) const;
        static bool Read(const std::string& filePath, SceneAsset& scene, std::string& error);
        bool Apply(World& world, const SceneAsset& scene, const std::wstring& fallbackShaderPath) const;
    };
}
