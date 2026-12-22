#pragma once

#include "Engine/GameState/IGameState.h"
#include "Engine/ECS/Components.h"
#include "Engine/ECS/RenderSystem.h"
#include "Engine/ECS/SceneSerializer.h"
#include "Engine/ECS/World.h"
#include "Engine/Scripting/ScriptSystem.h"
#include "Engine/Physics/PhysicsDebugRenderSystem.h"
#include "Engine/Physics/PhysicsSystem.h"

namespace UwU_Engine
{
    class UWU_API GameplayState : public IGameState
    {
    public:
        using StateFactory = std::function<std::shared_ptr<IGameState>()>;

        explicit GameplayState(StateFactory pauseFactory = nullptr,
            std::wstring shaderPath = L"Assets\\Shaders\\Color.hlsl",
            std::string scenePath = {});

        void OnEnter(const StateContext& ctx)  override;
        void OnExit(const StateContext& ctx)   override;
        void OnPause(const StateContext&) override { m_audio.SetPaused(true); }
        void OnResume(const StateContext&) override { m_audio.SetPaused(false); }
        AudioSystem& Audio() { return m_audio; }

        bool OnEvent(const StateContext& ctx, Event& e)  override;
        void FixedUpdate(const StateContext& ctx, float fixedDt) override;
        StateTransition Update(const StateContext& ctx, float dt) override;
        void            Render(const StateContext& ctx)           override;

        std::string Name() const override { return "Gameplay"; }
        World& GetWorld() { return m_world; }
        const World& GetWorld() const { return m_world; }
        bool IsPhysicsDebugVisible() const { return m_physicsDebugRenderSystem.IsVisible(); }
        void SetPhysicsDebugVisible(bool visible) { m_physicsDebugRenderSystem.SetVisible(visible); }
        bool ParallelMaterials() const { return m_renderSystem.parallelMaterials; }
        void SetParallelMaterials(bool enabled) { m_renderSystem.parallelMaterials = enabled; }
        bool IsSpatialCullingEnabled() const { return m_renderSystem.IsSpatialCullingEnabled(); }
        void SetSpatialCullingEnabled(bool enabled) { m_renderSystem.SetSpatialCullingEnabled(enabled); }
        void SetParallelPhysicsEnabled(bool enabled) { m_parallelPhysics = enabled; }
        size_t GetPhysicsContactCount() const { return m_physicsSystem.GetContacts().size(); }
        bool SaveSceneToFile(const std::string& scenePath);
        void RequestSceneLoad(const std::string& scenePath, bool updateScenePath = true);
        ScriptSystem& Scripts() { return m_scripts; }
        void SetScriptPlay(bool enabled);
        static std::filesystem::path ResolveAssetsRoot(const std::string& scenePath);
        bool HasScene() const { return m_hasScene; }
        bool IsSceneLoading() const { return m_pendingScene != nullptr; }
        const std::string& GetScenePath() const { return m_scenePath; }
        std::optional<bool> ApplyPendingSceneLoad(bool openInEditor = false);

    private:
        friend class EditorState;
        bool ApplyScene(const SceneAsset& scene, bool restoreSnapshot = false, bool openInEditor = false);
        void OnKeyPressed(KeyPressedEvent& ke);
        void SetupPhysicsEventLogging();
    private:
        StateFactory                   m_pauseFactory;
        std::shared_ptr<IGameState>    m_pendingPush;

        World        m_world;
        AudioSystem  m_audio;
        ScriptSystem m_scripts;
        bool m_scriptPlay = false;
        RenderSystem m_renderSystem;
        PhysicsSystem m_physicsSystem;
        bool m_parallelPhysics = true;
        PhysicsDebugRenderSystem m_physicsDebugRenderSystem;
        SceneSerializer m_sceneSerializer;
        std::wstring m_shaderPath;
        std::string m_scenePath;
        std::shared_ptr<Resource<SceneAsset>> m_pendingScene;
        std::string m_sceneFallbackPath;
        bool m_hasScene = false;
        bool m_updateScenePath = false;
    };

}
