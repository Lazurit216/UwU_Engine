#pragma once

#include "Engine/GameState/IGameState.h"
#include "Engine/ECS/CameraSystem.h"
#include "Engine/GameState/States/GameplayState.h"

struct ImVec2;

namespace UwU_Engine
{
    class UWU_API EditorState : public IGameState
    {
    public:
        explicit EditorState(std::shared_ptr<GameplayState> gameplayState, std::string scenePath = {}, bool startInPlay = false);

        void OnEnter(const StateContext& ctx) override;
        void OnExit(const StateContext& ctx) override;
        void OnPause(const StateContext& ctx) override;
        void OnResume(const StateContext& ctx) override;
        bool OnEvent(const StateContext& ctx, Event& e) override;
        void FixedUpdate(const StateContext& ctx, float fixedDt) override;
        StateTransition Update(const StateContext& ctx, float dt) override;
        void Render(const StateContext& ctx) override;
        unsigned FrameRateLimit() const override { return m_simulationEnabled ? 0 : 60; }
        std::string Name() const override { return "Editor"; }
        void SetCameraNavigation(CameraNavigation settings) { m_cameraSystem.navigation = settings; }

    private:
        void DrawEditorUi(const StateContext& ctx);
        void DrawDockspace();
        void DrawToolbar(const StateContext& ctx);
        void SaveCurrentScene();
        void TogglePlayMode();
        void DrawLoadSceneMenu();
        void DrawSceneWindow(const StateContext& ctx, World& world);
        void DrawSceneGizmos(const StateContext& ctx, World& world, const ImVec2& scenePos, const ImVec2& sceneSize);
        void DrawHierarchy(World& world);
        void DrawEntityNode(World& world, EntityId entity);
        void DrawInspector(World& world);
        void DrawEntityInspector(World& world, EntityId entity, bool prefab);
        void OpenPrefab(const std::filesystem::path& path, bool addToScene);
        bool SavePrefabChanges();
        bool LeavePrefab();
        void DrawTransform(TransformComponent& transform);
        void DrawComponentButtons(World& world, EntityId entity, bool prefab);
        void DrawHierarchyComponent(World& world, EntityId entity, HierarchyComponent& hierarchy);
        void DrawMeshAssetPicker(MeshRendererComponent& mesh);
        void DrawPrimitivePicker(MeshRendererComponent& mesh);
        void DrawMaterialAssetPicker(MeshRendererComponent& mesh);
        void AddDefaultMeshRenderer(World& world, EntityId entity);
        void DrawMaterialEditor(MeshRendererComponent& mesh);
        std::array<char, 96> m_instanceName{};
        std::string m_materialEditorError;
        std::array<float, 4> m_materialDraft{};
        unsigned int m_materialDraftId = 0;
        int m_materialDraftFrame = -2;
        void SetMaterialResourcePath(MeshRendererComponent& mesh, const std::filesystem::path& path);
        void SetEntityParent(World& world, EntityId entity, EntityId parent);
        void RemoveHierarchyComponent(World& world, EntityId entity);
        void DestroyEntityWithChildren(World& world, EntityId entity);
        void EnsureTransform(World& world, EntityId entity);
        std::wstring FindFallbackShaderPath(World& world) const;
        bool IsDescendantOf(const World& world, EntityId entity, EntityId possibleAncestor) const;
        void QueueDestroyEntity(EntityId entity);
        void QueueRemoveMeshRenderer(EntityId entity);
        void ApplyPendingEditorOperations(World& world);
        void UpdateStatistics(float dt);
        void DrawAssets();
        void DrawConsole();
        void DrawStatistics(World& world);
        void DrawAudio(World& world);
        bool m_showAudio = false;
        bool m_captureWithUI = true;
        std::array<char, 96> m_captureName{ "Sandbox" };
        bool m_audioEcho = true;
        bool m_audioCompressor = true;
        void DrawAssetDirectory(const std::filesystem::path& directory);
        void DrawAssetGrid();
        void HandleAssetItem(const std::filesystem::path& path);
        void RefreshAssets();
        void QueueSceneLoad(const std::filesystem::path& path);
        void ApplyPendingSceneLoad();
        void OpenAssetFile(const std::filesystem::path& path) const;
        void SelectFirstEntity(World& world);
        void DrawScriptInspector(World& world, EntityId entity, bool readOnly);

    private:
        std::shared_ptr<GameplayState> m_gameplayState;
        EntityId m_selectedEntity = kInvalidEntity;
        std::filesystem::path m_assetsRoot;
        std::filesystem::path m_assetFolder;
        std::filesystem::path m_selectedAsset;
        bool m_assetGrid = false;
        std::string m_assetError;
        struct PrefabEdit
        {
            std::filesystem::path path;
            std::filesystem::file_time_type modified;
            World world;
            EntityId entity = kInvalidEntity;
            SceneAsset initial;
            std::string error;
        };
        std::optional<PrefabEdit> m_prefab;
        SceneAsset m_playSnapshot;
        std::vector<std::filesystem::path> m_assetEntries;
        struct AssetDirectory
        {
            std::vector<std::filesystem::path> folders;
            std::vector<std::filesystem::path> files;
        };
        std::unordered_map<std::filesystem::path, AssetDirectory> m_assetDirectories;

        bool m_startInPlay = false;
        bool m_simulationEnabled = false;
        CameraControlSystem m_cameraSystem;
        bool m_cameraDrag = false;
        bool m_dockLayoutBuilt = false;
        uint32_t m_sceneDockNodeId = 0;
        bool m_showTraceLogs = true;
        bool m_showInfoLogs = true;
        bool m_showWarnLogs = true;
        bool m_showErrorLogs = true;
        bool m_showEventLogs = false;
        int m_gizmoOperation = 0;
        int m_gizmoMode = 0;
        bool m_gizmoSnap = false;
        float m_rotationSnapDegrees = 15.0f;
        float m_gizmoSnapValues[3] = { 0.1f, 0.1f, 0.1f };
        float m_lastFrameTimeMs = 0.0f;
        float m_averageFps = 0.0f;
        float m_statsTimer = 0.0f;
        int m_statsFrameCount = 0;
        std::vector<EntityId> m_pendingEntityDeletes;
        std::vector<EntityId> m_pendingMeshRendererRemovals;
    };
}
