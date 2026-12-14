#pragma once

#include "Engine/Core.h"
#include "Engine/ECS/World.h"
#include "Engine/ECS/ScriptComponent.h"
#include "Engine/Resources/ResourceTypes.h"

namespace UwU_Engine
{
    class UWU_API SceneSerializer
    {
    public:
        static SceneAsset Capture(const World& world);
        static bool Matches(const World& world, const SceneAsset& snapshot);
        bool Save(World& world, const std::string& filePath) const;
        static bool Read(const std::string& filePath, SceneAsset& scene, std::string& error);
        static const std::vector<ScriptComponent>& Scripts(const SceneAsset& scene);
        static SceneAsset ReadPrefab(const std::filesystem::path& path, std::optional<ScriptComponent>& script);
        static void SavePrefab(const std::filesystem::path& path, const SceneAsset& initial, const SceneAsset& edited);
        static void ApplyPrefab(World& world, EntityId reserved, const SceneAsset& prefab,
            const std::wstring& fallbackShaderPath);
        bool Apply(World& world, const SceneAsset& scene, const std::wstring& fallbackShaderPath) const;
    };
}
