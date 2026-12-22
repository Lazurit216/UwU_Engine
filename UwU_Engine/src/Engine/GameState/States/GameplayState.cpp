#include "uwupch.h"
#include "GameplayState.h"

#include <imgui.h>

namespace UwU_Engine
{
    namespace
    {
        std::string MakeSceneSavePath(const std::string& scenePath)
        {
            std::filesystem::path path(scenePath);
            const std::string stem = path.stem().string();
            const std::string extension = path.extension().string();
            path.replace_filename(stem + "_saved" + extension);
            return path.string();
        }
    }

    GameplayState::GameplayState(StateFactory pauseFactory, std::wstring shaderPath, std::string scenePath)
        : m_pauseFactory(std::move(pauseFactory))
        , m_shaderPath(std::move(shaderPath))
        , m_scenePath(std::move(scenePath))
    {
    }

    void GameplayState::OnEnter(const StateContext& ctx)
    {
        m_pendingPush.reset();
        const auto root = ResolveAssetsRoot(m_scenePath);
        if (ctx.jobs) m_audio.Initialize(*ctx.jobs, root);
        m_scripts.Initialize(root, m_shaderPath, &m_audio);
        SetupPhysicsEventLogging();
        m_physicsDebugRenderSystem.SetShaderPath(m_shaderPath);
        m_sceneFallbackPath.clear();
        m_updateScenePath = false;
        m_pendingScene = ResourceManager::Instance().LoadSceneAsync(m_scenePath);
        ApplyPendingSceneLoad();
    }

    void GameplayState::OnExit(const StateContext& ctx)
    {
        m_pendingPush.reset();
        m_pendingScene.reset();
        m_scriptPlay = false;
        m_hasScene = false;
        m_scripts.Shutdown();
        m_audio.Shutdown();
        m_renderSystem.Shutdown(m_world);
        m_physicsDebugRenderSystem.Shutdown();
        m_physicsSystem.ClearEventListeners();
        m_physicsSystem.ResetScene();
        m_world.Clear();
    }

    void GameplayState::SetScriptPlay(bool enabled)
    {
        m_scriptPlay = enabled;
        if (enabled)
        {
            m_audio.BeginScene(m_world);
            m_scripts.BeginPlay(m_world);
        }
        else
        {
            m_scripts.EndPlay();
            m_audio.EndScene();
        }
    }

    bool GameplayState::SaveSceneToFile(const std::string& scenePath)
    {
        return m_sceneSerializer.Save(m_world, scenePath);
    }

    void GameplayState::RequestSceneLoad(const std::string& scenePath, bool updateScenePath)
    {
        m_scripts.CancelReload();
        UWU_PROFILE_MESSAGE("Scene load requested");
        m_pendingScene = ResourceManager::Instance().LoadSceneAsync(scenePath, true);
        m_sceneFallbackPath.clear();
        m_updateScenePath = updateScenePath;
    }

    std::optional<bool> GameplayState::ApplyPendingSceneLoad(bool openInEditor)
    {
        if (!m_pendingScene || m_pendingScene->IsLoading())
            return std::nullopt;

        auto scene = std::move(m_pendingScene);
        if (!scene->IsLoaded())
        {
            UWU_ENGINE_WARN("[Gameplay] Could not load scene '{}': {}", scene->GetPath(), scene->GetError());
            if (!m_sceneFallbackPath.empty())
            {
                m_pendingScene = ResourceManager::Instance().LoadSceneAsync(m_sceneFallbackPath, true);
                m_sceneFallbackPath.clear();
                return std::nullopt;
            }
            return false;
        }

        if (!ApplyScene(scene->GetData(), false, openInEditor && m_updateScenePath))
            return false;

        if (m_updateScenePath)
            m_scenePath = scene->GetPath();
        UWU_PROFILE_MESSAGE("Scene applied");
        UWU_ENGINE_INFO("[Gameplay] Scene loaded from '{}'", scene->GetPath());
        return true;
    }

    bool GameplayState::ApplyScene(const SceneAsset& scene, bool restoreSnapshot, bool openInEditor)
    {
        // Edit must remain reachable if a Lua reload changed a module during Play.
        if (!scene.document || (!restoreSnapshot && !m_scripts.ValidateScene(scene))) return false;
        World next;
        if (!m_sceneSerializer.Apply(next, scene, m_shaderPath))
            return false;

        m_scripts.EndPlay();
        m_audio.EndScene();
        m_renderSystem.Shutdown(m_world);
        m_physicsDebugRenderSystem.Shutdown();
        m_physicsSystem.ResetScene();
        m_world = std::move(next);
        m_hasScene = true;
        if (openInEditor) m_scriptPlay = false;
        if (m_scriptPlay) SetScriptPlay(true);
        return true;
    }

    bool GameplayState::OnEvent(const StateContext& ctx, Event& e)
    {
        EventDispatcher d(e);
        d.Dispatch<KeyPressedEvent>(
            std::bind(&GameplayState::OnKeyPressed, this, std::placeholders::_1),
            EventType::KeyPressed);
        return e.Handled;
    }

    void GameplayState::OnKeyPressed(KeyPressedEvent& ke)
    {
        if (ke.GetKeyCode() == VK_ESCAPE && m_pauseFactory)
        {
            UWU_ENGINE_INFO("[Gameplay] Escape - pushing pause");
            m_pendingPush = m_pauseFactory();
            ke.Handled = true;
            return;
        }

        if (ke.GetKeyCode() == VK_F5)
        {
            if (m_hasScene && !IsSceneLoading() && !m_scenePath.empty())
                SaveSceneToFile(MakeSceneSavePath(m_scenePath));
            ke.Handled = true;
            return;
        }

        if (ke.GetKeyCode() == VK_F9)
        {
            if (!IsSceneLoading() && !m_scenePath.empty())
            {
                RequestSceneLoad(MakeSceneSavePath(m_scenePath), false);
                m_sceneFallbackPath = m_scenePath;
            }
            ke.Handled = true;
        }

        if (ke.GetKeyCode() == VK_F3)
        {
            m_physicsDebugRenderSystem.ToggleVisible();
            UWU_ENGINE_INFO("[Gameplay] Physics debug draw: {}",
                m_physicsDebugRenderSystem.IsVisible() ? "enabled" : "disabled");
            ke.Handled = true;
        }
    }

    void GameplayState::FixedUpdate(const StateContext& ctx, float fixedDt)
    {
        if (IsSceneLoading()) return;

        m_physicsSystem.FixedUpdate(m_world, fixedDt, m_parallelPhysics ? ctx.jobs : nullptr);
    }

    StateTransition GameplayState::Update(const StateContext& ctx, float dt)
    {
        ApplyPendingSceneLoad();
        if (m_pendingPush)
        {
            auto s = std::move(m_pendingPush);
            return StateTransition::Push(s);
        }

        if (!IsSceneLoading()) m_scripts.Update(m_world, ctx.input, dt, &m_physicsSystem);
        m_audio.Update(dt);
        return StateTransition::None();
    }

    void GameplayState::Render(const StateContext& ctx)
    {
        if (!ctx.renderer) return;

        if (m_renderSystem.Render(m_world, ctx.renderer, ctx.jobs))
            m_physicsDebugRenderSystem.Render(m_world, ctx.renderer);

        if (ImGui::GetCurrentContext() && (m_pendingScene || m_renderSystem.IsLoadingResources()))
        {
            const ImGuiViewport* viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(ImVec2(viewport->GetCenter().x, viewport->WorkPos.y + 36.0f),
                ImGuiCond_Always, ImVec2(0.5f, 0.0f));
            ImGui::Begin("Scene loading status", nullptr, ImGuiWindowFlags_NoDecoration
                | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking
                | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs);
            ImGui::TextUnformatted(m_pendingScene ? "Loading scene..." : "Preparing scene resources...");
            ImGui::End();
        }
    }

    void GameplayState::SetupPhysicsEventLogging()
    {
        m_physicsSystem.ClearEventListeners();
        m_physicsSystem.AddEventListener(
            [this](const PhysicsEvent& event)
            {
                if (event.kind != PhysicsEventKind::CollisionEnter
                    && event.kind != PhysicsEventKind::TriggerEnter)
                    return;

                const auto* tagA = m_world.GetComponent<TagComponent>(event.contact.a);
                const auto* tagB = m_world.GetComponent<TagComponent>(event.contact.b);
                UWU_ENGINE_INFO("[Physics] {}: {} <-> {}",
                    event.kind == PhysicsEventKind::TriggerEnter ? "Trigger" : "Collision",
                    tagA ? tagA->name : std::to_string(event.contact.a),
                    tagB ? tagB->name : std::to_string(event.contact.b));
            });
    }

    std::filesystem::path GameplayState::ResolveAssetsRoot(const std::string& scenePath)
    {
        if (scenePath.empty())
            return "Assets";

        std::filesystem::path path(scenePath);
        path = path.lexically_normal();

        std::filesystem::path result;
        for (const auto& part : path)
        {
            result /= part;
            if (part == "Assets")
                return result;
        }

        return path.parent_path().parent_path();
    }
}
