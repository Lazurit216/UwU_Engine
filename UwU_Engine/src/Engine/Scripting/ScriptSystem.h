#pragma once

#include "Engine/Core.h"
#include "Engine/ECS/ScriptComponent.h"
#include <filesystem>
#include <memory>

namespace UwU_Engine
{
    class World;
    class InputManager;
    class PhysicsSystem;
    class JobSystem;
    class AudioSystem;
    struct SceneAsset;

    class UWU_API ScriptSystem
    {
    public:
        ScriptSystem();
        ~ScriptSystem();
        void Initialize(const std::filesystem::path& assetsRoot, const std::wstring& fallbackShader, AudioSystem* audio = nullptr);
        void Shutdown();
        bool ValidateScene(const SceneAsset& scene, std::string* error = nullptr) const;
        void BeginPlay(World& world);
        void EndPlay();
        void Update(World& world, const InputManager* input, float dt, const PhysicsSystem* physics = nullptr);
        void RequestReload(JobSystem* jobs, bool preserveState = true);
        void PollReload(World& world, JobSystem* jobs);
        void CancelReload();
        void ApplyPendingReload(World& world);
        const ScriptSchema* Schema(const std::string& module) const;
        const std::string& Status() const;
        const std::string& GameText() const;
    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
