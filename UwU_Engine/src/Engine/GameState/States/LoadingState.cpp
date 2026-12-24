#include "uwupch.h"
#include "LoadingState.h"

#include "Engine/Resources/ResourceManager.h"
#include "Engine/Profiling.h"

#include <imgui.h>

namespace UwU_Engine
{
    namespace
    {
        constexpr ImGuiWindowFlags kLoadingWindowFlags = ImGuiWindowFlags_NoDecoration
            | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking
            | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs;

        std::string NarrowPath(const std::wstring& value)
        {
            const auto utf8 = std::filesystem::path(value).u8string();
            return {utf8.begin(), utf8.end()};
        }

        std::string NormalizePath(const std::string& path)
        {
            if (path.empty())
                return {};

            return std::filesystem::path(path).lexically_normal().string();
        }

    }

    LoadingState::LoadingState(StateFactory nextFactory, float minimumDisplaySeconds)
        : LoadingState(std::move(nextFactory), ScenePreloadDesc{}, minimumDisplaySeconds)
    {
    }

    LoadingState::LoadingState(
        StateFactory nextFactory,
        ScenePreloadDesc preloadDesc,
        float minimumDisplaySeconds)
        : m_nextFactory(std::move(nextFactory))
        , m_preloadDesc(std::move(preloadDesc))
        , m_minimumDisplaySeconds(minimumDisplaySeconds)
    {
    }

    void LoadingState::OnEnter(const StateContext& ctx)
    {
        UWU_PROFILE_ZONE("Queue scene preload");
        UWU_PROFILE_MESSAGE("Scene preload started");
        m_elapsed = 0.0f;
        m_lastLoggedProgress = -1.0f;
        m_sceneResourcesQueued = false;
        m_sceneResource.reset();
        m_trackedResources.clear();
        m_meshResources.clear();
        m_materialResources.clear();
        m_meshPaths.clear();
        m_texturePaths.clear();
        m_shaderPaths.clear();
        m_materialPaths.clear();

        StartPreload();
    }

    StateTransition LoadingState::Update(const StateContext& ctx, float dt)
    {
        UWU_PROFILE_ZONE("Check scene preload");
        m_elapsed += dt;
        const bool sceneScanned = QueueSceneResources();
        const bool dependenciesQueued = UpdateDependentResources();

        const float progress = GetProgress();
        UWU_PROFILE_PLOT("Scene preload progress (%)", static_cast<double>(progress) * 100.0);
        if (progress - m_lastLoggedProgress >= 0.25f || (progress >= 1.0f && m_lastLoggedProgress < 1.0f))
        {
            UWU_ENGINE_INFO("[LoadingState] Resource loading progress: {:.0f}% ({}/{})",
                progress * 100.0f,
                static_cast<int>(std::round(progress * static_cast<float>(m_trackedResources.size()))),
                m_trackedResources.size());
            m_lastLoggedProgress = progress;
        }

        if (sceneScanned && dependenciesQueued && progress >= 1.0f && m_elapsed >= m_minimumDisplaySeconds)
        {
            UWU_PROFILE_MESSAGE("Scene preload finished; transition requested");
            UWU_ENGINE_INFO("[LoadingState] Resource loading complete - transitioning");
            return m_nextFactory ? StateTransition::Replace(m_nextFactory()) : StateTransition::None();
        }

        return StateTransition::None();
    }

    void LoadingState::Render(const StateContext& /*ctx*/)
    {
        if (!ImGui::GetCurrentContext())
            return;

        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("Loading resources", nullptr, kLoadingWindowFlags);
        ImGui::TextUnformatted("Loading scene resources...");
        ImGui::ProgressBar(GetProgress(), ImVec2(240.0f, 0.0f));
        ImGui::End();
    }

    void LoadingState::StartPreload()
    {
        m_sceneResource = ResourceManager::Instance().LoadSceneAsync(m_preloadDesc.scenePath);
        TrackResource(m_sceneResource);
        QueueShader(NarrowPath(m_preloadDesc.fallbackShaderPath));
    }

    bool LoadingState::QueueSceneResources()
    {
        if (m_sceneResourcesQueued || !m_sceneResource)
            return true;

        const ResourceState state = m_sceneResource->GetState();
        if (state == ResourceState::Loading)
            return false;

        m_sceneResourcesQueued = true;
        if (state == ResourceState::Loaded)
        {
            const auto& scene = m_sceneResource->GetData();
            for (const auto& path : scene.meshes)
                QueueMesh(path);
            for (const auto& path : scene.materials)
                QueueMaterial(path);
            for (const auto& path : scene.textures)
                QueueTexture(path);
            for (const auto& path : scene.shaders)
                QueueShader(path);
        }

        return true;
    }

    bool LoadingState::UpdateDependentResources()
    {
        std::erase_if(m_meshResources, [this](const auto& resource)
        {
            const auto state = resource->GetState();
            if (state == ResourceState::Loaded)
            {
                const auto& material = resource->GetData().material;
                // FBX files may refer to a texture on the artist's machine.
                // The scene's material can provide a local replacement.
                std::error_code ec;
                if (material.hasDiffuseTexture && std::filesystem::is_regular_file(material.diffuseTexturePath, ec))
                    QueueTexture(material.diffuseTexturePath);
            }
            return state == ResourceState::Loaded || state == ResourceState::Failed;
        });

        std::erase_if(m_materialResources, [this](const auto& resource)
        {
            const auto state = resource->GetState();
            if (state == ResourceState::Loaded)
            {
                const auto& asset = resource->GetData();
                if (asset.hasTexturePath)
                    QueueTexture(asset.material.texturePath);
                if (asset.hasShaderPath)
                    QueueShader(NarrowPath(asset.material.shaderPath));
            }
            return state == ResourceState::Loaded || state == ResourceState::Failed;
        });
        return m_meshResources.empty() && m_materialResources.empty();
    }

    void LoadingState::TrackResource(const std::shared_ptr<IResource>& resource)
    {
        if (resource)
            m_trackedResources.push_back(resource);
    }

    void LoadingState::QueueMesh(const std::string& path)
    {
        const std::string normalized = NormalizePath(path);
        if (normalized.empty() || !m_meshPaths.insert(normalized).second)
            return;

        auto resource = ResourceManager::Instance().LoadAsync<MeshAsset>(normalized);
        if (resource)
        {
            m_meshResources.push_back(resource);
            TrackResource(resource);
        }
    }

    void LoadingState::QueueTexture(const std::string& path)
    {
        const std::string normalized = NormalizePath(path);
        if (normalized.empty() || !m_texturePaths.insert(normalized).second)
            return;

        TrackResource(ResourceManager::Instance().LoadAsync<TextureAsset>(normalized));
    }

    void LoadingState::QueueShader(const std::string& path)
    {
        const std::string normalized = NormalizePath(path);
        if (normalized.empty() || !m_shaderPaths.insert(normalized).second)
            return;

        TrackResource(ResourceManager::Instance().LoadAsync<ShaderAsset>(normalized));
    }

    void LoadingState::QueueMaterial(const std::string& path)
    {
        const std::string normalized = NormalizePath(path);
        if (normalized.empty() || !m_materialPaths.insert(normalized).second)
            return;

        auto resource = ResourceManager::Instance().LoadAsync<MaterialAsset>(normalized);
        if (resource)
        {
            m_materialResources.push_back(resource);
            TrackResource(resource);
        }
    }

    float LoadingState::GetProgress() const
    {
        if (m_trackedResources.empty())
            return 1.0f;

        size_t completed = 0;
        for (const auto& resource : m_trackedResources)
        {
            if (!resource)
            {
                ++completed;
                continue;
            }

            const ResourceState state = resource->GetState();
            if (state != ResourceState::Unloaded && state != ResourceState::Loading)
                ++completed;
        }

        return static_cast<float>(completed) / static_cast<float>(m_trackedResources.size());
    }
}
