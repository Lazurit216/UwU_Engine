#pragma once
// Prototype gameplay state.
// Logs deltatime each frame (satisfies the "deltatime logging" requirement).
// In a real project this state would own the scene, camera, entities, etc.

#include "Engine/GameState/IGameState.h"
#include "Engine/ECS/CameraSystem.h"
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
            std::string scenePath = "Assets\\Scenes\\scene_test.json");

        void OnEnter(const StateContext& ctx)  override;
        void OnPause(const StateContext& ctx)  override;
        void OnResume(const StateContext& ctx)  override;
        void OnExit(const StateContext& ctx)   override;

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
        bool IsSceneLoading() const { return m_pendingScene != nullptr; }
        const std::string& GetScenePath() const { return m_scenePath; }
        std::optional<bool> ApplyPendingSceneLoad();
        void UpdateEditorCamera(const StateContext& ctx, float dt);

    private:
        void OnKeyPressed(KeyPressedEvent& ke);
        void BuildDemoScene();
        void BindDemoSceneEntities();
        EntityId FindEntityByTag(const std::string& name);
        EntityId CreateTriangleEntity(const std::string& name,
            const TransformComponent& transform, const Color4& color);
        EntityId CreatePrimitiveEntity(const std::string& name,
            PrimitiveType primitive, const TransformComponent& transform, const Color4& color);
        EntityId CreateCameraEntity();
        void UpdateDemoScene(const StateContext& ctx, float dt);
        void ApplyControlledPhysicsInput(const StateContext& ctx, float fixedDt);
        void BindInputActions(InputManager* input) const;
        void SetupPhysicsEventLogging();
    private:
        StateFactory                   m_pauseFactory;
        std::shared_ptr<IGameState>    m_pendingPush;

        World        m_world;
        ScriptSystem m_scripts;
        bool m_scriptPlay = false;
        RenderSystem m_renderSystem;
        PhysicsSystem m_physicsSystem;
        bool m_parallelPhysics = true;
        PhysicsDebugRenderSystem m_physicsDebugRenderSystem;
        CameraControlSystem m_cameraSystem;
        SceneSerializer m_sceneSerializer;
        std::wstring m_shaderPath;
        std::string m_scenePath;
        std::string m_sceneSavePath;
        std::shared_ptr<Resource<SceneAsset>> m_pendingScene;
        std::string m_sceneFallbackPath;
        bool m_buildDemoOnLoadFailure = false;
        bool m_updateScenePath = false;

        EntityId m_controlledEntity = kInvalidEntity;
        EntityId m_controlledChildEntity = kInvalidEntity;
        EntityId m_spinnerEntity = kInvalidEntity;
        EntityId m_modelEntity = kInvalidEntity;
        EntityId m_cameraEntity = kInvalidEntity;
        EntityId m_platformEntity = kInvalidEntity;
        EntityId m_sphereEntity = kInvalidEntity;
        EntityId m_boxEntity = kInvalidEntity;

        // Input speeds (could come from config)
        float m_moveSpeed = 0.6f;
        float m_scaleSpeed = 0.5f;
        float m_rotateSpeed = 1.8f;

        // Stats logging
        float m_totalTime = 0.f;
        int   m_frameCount = 0;
        float m_logTimer = 0.f;
        static constexpr float kLogInterval = 1.f;
    };

}
