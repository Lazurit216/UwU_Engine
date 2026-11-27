#include "uwupch.h"
#include "ResourceManager.h"

#include "Engine/ECS/SceneSerializer.h"

#include "Engine/Resources/MaterialLoader.h"
#include "Engine/Resources/MeshLoader.h"
#include "Engine/Resources/ShaderLoader.h"
#include "Engine/Resources/TextureLoader.h"

namespace UwU_Engine
{
    ResourceManager& ResourceManager::Instance()
    {
        static ResourceManager manager;
        return manager;
    }

    std::shared_ptr<Resource<MeshAsset>> ResourceManager::LoadMesh(const std::string& path)
    {
        return LoadWithCache<MeshAsset>(
            path,
            m_meshCache,
            [](const std::string& normalizedPath, MeshAsset& out, std::string& error)
            {
                return MeshLoader::Load(normalizedPath, out, error);
            },
            "mesh");
    }

    std::shared_ptr<Resource<TextureAsset>> ResourceManager::LoadTexture(const std::string& path)
    {
        return LoadWithCache<TextureAsset>(
            path,
            m_textureCache,
            [](const std::string& normalizedPath, TextureAsset& out, std::string& error)
            {
                return TextureLoader::Load(normalizedPath, out, error);
            },
            "texture");
    }

    std::shared_ptr<Resource<ShaderAsset>> ResourceManager::LoadShader(const std::string& path)
    {
        return LoadWithCache<ShaderAsset>(
            path,
            m_shaderCache,
            [](const std::string& normalizedPath, ShaderAsset& out, std::string& error)
            {
                return ShaderLoader::Load(normalizedPath, out, error);
            },
            "shader");
    }

    std::shared_ptr<Resource<MaterialAsset>> ResourceManager::LoadMaterial(const std::string& path)
    {
        return LoadWithCache<MaterialAsset>(
            path,
            m_materialCache,
            [](const std::string& normalizedPath, MaterialAsset& out, std::string& error)
            {
                return MaterialLoader::Load(normalizedPath, out, error);
            },
            "material");
    }

    std::shared_ptr<Resource<MeshAsset>> ResourceManager::LoadMeshAsync(const std::string& path)
    {
        return LoadWithCacheAsync<MeshAsset>(
            path,
            m_meshCache,
            [](const std::string& normalizedPath, MeshAsset& out, std::string& error)
            {
                return MeshLoader::Load(normalizedPath, out, error);
            },
            "mesh");
    }

    std::shared_ptr<Resource<TextureAsset>> ResourceManager::LoadTextureAsync(const std::string& path)
    {
        return LoadWithCacheAsync<TextureAsset>(
            path,
            m_textureCache,
            [](const std::string& normalizedPath, TextureAsset& out, std::string& error)
            {
                return TextureLoader::Load(normalizedPath, out, error);
            },
            "texture");
    }

    std::shared_ptr<Resource<ShaderAsset>> ResourceManager::LoadShaderAsync(const std::string& path)
    {
        return LoadWithCacheAsync<ShaderAsset>(
            path,
            m_shaderCache,
            [](const std::string& normalizedPath, ShaderAsset& out, std::string& error)
            {
                return ShaderLoader::Load(normalizedPath, out, error);
            },
            "shader");
    }

    std::shared_ptr<Resource<MaterialAsset>> ResourceManager::LoadMaterialAsync(const std::string& path)
    {
        return LoadWithCacheAsync<MaterialAsset>(
            path,
            m_materialCache,
            [](const std::string& normalizedPath, MaterialAsset& out, std::string& error)
            {
                return MaterialLoader::Load(normalizedPath, out, error);
            },
            "material");
    }

    std::shared_ptr<Resource<SceneAsset>> ResourceManager::LoadSceneAsync(const std::string& path, bool refresh)
    {
        return LoadWithCacheAsync(path, m_sceneCache, SceneSerializer::Read, "scene", refresh);
    }

    void ResourceManager::StartAsyncLoads(JobSystem& jobs)
    {
        if (m_jobs || jobs.WorkerCount() == 0)
            throw std::logic_error("ResourceManager requires one running JobSystem");

        // Keep the enkiTS submission pipe far from saturation.
        m_maxActiveLoads = (std::min)(4u, jobs.WorkerCount());
        m_activeLoads.reserve(m_maxActiveLoads);
        m_jobs = &jobs;
    }

    void ResourceManager::EnqueueLoad(PendingLoad load)
    {
        if (m_jobs)
            m_pendingLoads.push_back(std::move(load));
        else
            load.resource->MarkFailed("resource loading is stopped");
    }

    void ResourceManager::PumpAsyncLoads()
    {
        UWU_PROFILE_ZONE("Resource job pump");
        if (!m_jobs)
            return;

        std::erase_if(m_activeLoads, JobSystem::IsComplete);
        const size_t toSubmit = (std::min)(m_pendingLoads.size(), m_maxActiveLoads - m_activeLoads.size());
        for (size_t i = 0; i < toSubmit; ++i)
        {
            PendingLoad load = std::move(m_pendingLoads.front());
            m_pendingLoads.pop_front();
            try
            {
                m_activeLoads.push_back(m_jobs->Submit(std::move(load.read), JobPriority::Background));
            }
            catch (const std::exception& error)
            {
                load.resource->MarkFailed(error.what());
                UWU_ENGINE_ERROR("[ResourceManager] Cannot schedule '{}': {}", load.resource->GetPath(), error.what());
            }
        }

        UWU_PROFILE_PLOT("Resource jobs queued", static_cast<int64_t>(m_pendingLoads.size()));
        UWU_PROFILE_PLOT("Resource jobs in flight", static_cast<int64_t>(m_activeLoads.size()));
    }

    void ResourceManager::StopAsyncLoads(JobSystem& jobs)
    {
        if (m_jobs != &jobs)
            return;

        UWU_PROFILE_ZONE("Resource loading shutdown");
        std::erase_if(m_activeLoads, JobSystem::IsComplete);
        UWU_ENGINE_INFO("[ResourceManager] Stopping loading: {} queued, {} submitted",
            m_pendingLoads.size(), m_activeLoads.size());
        for (const PendingLoad& load : m_pendingLoads)
            load.resource->MarkFailed("resource loading stopped during shutdown");
        m_pendingLoads.clear();
        Clear();
        m_jobs = nullptr;
    }

    void ResourceManager::WaitForAsyncLoads()
    {
        while (!m_pendingLoads.empty() || !m_activeLoads.empty())
        {
            PumpAsyncLoads();
            for (const auto& job : m_activeLoads)
                m_jobs->Wait(job);
            m_activeLoads.clear();
        }
    }

    void ResourceManager::Clear()
    {
        WaitForAsyncLoads();

        std::scoped_lock lock(m_cacheMutex);
        m_meshCache.clear();
        m_textureCache.clear();
        m_shaderCache.clear();
        m_materialCache.clear();
        m_sceneCache.clear();
    }

    std::string ResourceManager::NormalizePath(const std::string& path) const
    {
        if (path.empty())
            return {};

        std::filesystem::path fsPath(path);
        fsPath = fsPath.lexically_normal();
        return fsPath.string();
    }
}
