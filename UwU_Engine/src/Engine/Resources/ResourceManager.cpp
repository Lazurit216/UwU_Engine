#include "uwupch.h"
#include "ResourceManager.h"

#include "Engine/ECS/SceneSerializer.h"
#include "Engine/Profiling.h"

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

    template<typename T>
    std::shared_ptr<Resource<T>> ResourceManager::LoadCached(const std::string& path, Cache<T>& cache,
        bool (*loader)(const std::string&, T&, std::string&), const char* typeName, LoadMode mode, bool refresh)
    {
        if (path.empty())
            return nullptr;

        const std::string normalized = std::filesystem::path(path).lexically_normal().string();
        std::unique_lock lock(m_cacheMutex);
        const auto found = cache.find(normalized);
        std::shared_ptr<Resource<T>> resource;
        if (found != cache.end() && !refresh)
        {
            resource = found->second;
            if (mode == LoadMode::Queued)
                return resource;
        }
        else
        {
            resource = std::make_shared<Resource<T>>(normalized);
            resource->MarkLoading();
            if (mode == LoadMode::Queued && !m_jobs)
            {
                resource->MarkFailed("resource loading is stopped");
                return resource;
            }
        }

        // A synchronous caller can claim a queued read, or wait for its running worker.
        // Both callers share the result, including failures.
        auto read = [resource, loader, typeName]
        {
            std::call_once(resource->m_loadOnce, [&]
            {
                UWU_PROFILE_ZONE("Resource load");
                const auto& path = resource->GetPath();
                std::string error;
                try
                {
                    T data;
                    std::error_code ec;
                    const auto stamp = std::filesystem::last_write_time(path, ec);
                    resource->m_lastWriteTime = stamp;
                    if (loader(path, data, error))
                    {
                        resource->SetDataLoaded(std::move(data), stamp);
                        UWU_ENGINE_INFO("[ResourceManager] Loaded {} '{}'", typeName, path);
                        return;
                    }
                    if constexpr (std::is_same_v<T, MaterialAsset> || std::is_same_v<T, ShaderAsset>)
                        resource->GetData() = std::move(data);
                }
                catch (const std::exception& ex)
                {
                    error = ex.what();
                }
                catch (...)
                {
                    error = "unknown loader exception";
                }
                resource->MarkFailed(error);
                UWU_ENGINE_WARN("[ResourceManager] {} '{}' failed: {}", typeName, path, error);
            });
        };

        if (mode == LoadMode::Queued)
            m_pendingLoads.push_back({ resource, std::move(read) });

        if (found == cache.end() || refresh)
            cache.insert_or_assign(normalized, resource);
        lock.unlock();

        if (mode == LoadMode::Immediate)
            read();
        return resource;
    }

    std::shared_ptr<Resource<MeshAsset>> ResourceManager::LoadMesh(const std::string& path)
    {
        return LoadCached(path, m_meshCache, MeshLoader::Load, "mesh", LoadMode::Immediate);
    }

    std::shared_ptr<Resource<TextureAsset>> ResourceManager::LoadTexture(const std::string& path)
    {
        return LoadCached(path, m_textureCache, TextureLoader::Load, "texture", LoadMode::Immediate);
    }

    std::shared_ptr<Resource<ShaderAsset>> ResourceManager::LoadShader(const std::string& path)
    {
        return LoadCached(path, m_shaderCache, ShaderLoader::Load, "shader", LoadMode::Immediate);
    }

    std::shared_ptr<Resource<MaterialAsset>> ResourceManager::LoadMaterial(const std::string& path)
    {
        return LoadCached(path, m_materialCache, MaterialLoader::Load, "material", LoadMode::Immediate);
    }

    std::shared_ptr<Resource<MeshAsset>> ResourceManager::LoadMeshAsync(const std::string& path)
    {
        return LoadCached(path, m_meshCache, MeshLoader::Load, "mesh", LoadMode::Queued);
    }

    std::shared_ptr<Resource<TextureAsset>> ResourceManager::LoadTextureAsync(const std::string& path)
    {
        return LoadCached(path, m_textureCache, TextureLoader::Load, "texture", LoadMode::Queued);
    }

    std::shared_ptr<Resource<ShaderAsset>> ResourceManager::LoadShaderAsync(const std::string& path)
    {
        return LoadCached(path, m_shaderCache, ShaderLoader::Load, "shader", LoadMode::Queued);
    }

    std::shared_ptr<Resource<MaterialAsset>> ResourceManager::LoadMaterialAsync(const std::string& path, bool refresh)
    {
        if (refresh) ++m_materialGeneration;
        return LoadCached(path, m_materialCache, MaterialLoader::Load, "material", LoadMode::Queued, refresh);
    }

    std::shared_ptr<Resource<SceneAsset>> ResourceManager::LoadSceneAsync(const std::string& path, bool refresh)
    {
        return LoadCached(path, m_sceneCache, SceneSerializer::Read, "scene", LoadMode::Queued, refresh);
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

    void ResourceManager::FailUnstartedLoad(IResource& resource, const std::string& error)
    {
        std::call_once(resource.m_loadOnce, [&] { resource.MarkFailed(error); });
    }

    void ResourceManager::PollMaterialFiles()
    {
        const auto now = std::chrono::steady_clock::now();
        if (now < m_nextMaterialPoll) return;
        m_nextMaterialPoll = now + std::chrono::milliseconds(500);
        auto changed = [](const auto& file, auto stamp)
        {
            std::error_code ec;
            return std::filesystem::last_write_time(file, ec) != stamp;
        };
        auto refresh = [&](auto& cache, auto loader, const char* type)
        {
            std::vector<std::string> paths;
            {
                std::scoped_lock lock(m_cacheMutex);
                for (const auto& [path, resource] : cache)
                {
                    if (resource->IsLoading()) continue;
                    bool dirty = changed(path, resource->GetLastWriteTime());
                    if constexpr (requires { resource->GetData().dependencies; })
                        for (const auto& [dependency, stamp] : resource->GetData().dependencies)
                            dirty |= changed(dependency, stamp);
                    if (dirty) paths.push_back(path);
                }
            }
            for (const auto& path : paths)
            {
                LoadCached(path, cache, loader, type, LoadMode::Queued, true);
                ++m_materialGeneration;
            }
        };
        refresh(m_materialCache, MaterialLoader::Load, "material");
        refresh(m_shaderCache, ShaderLoader::Load, "shader");
        refresh(m_textureCache, TextureLoader::Load, "texture");
    }

    void ResourceManager::PumpAsyncLoads()
    {
        UWU_PROFILE_ZONE("Resource job pump");
        if (!m_jobs)
            return;

        PollMaterialFiles();
        std::erase_if(m_activeLoads, JobSystem::IsComplete);
        while (!m_pendingLoads.empty() && m_activeLoads.size() < m_maxActiveLoads)
        {
            PendingLoad load = std::move(m_pendingLoads.front());
            m_pendingLoads.pop_front();
            if (!load.resource->IsLoading())
                continue;
            try
            {
                m_activeLoads.push_back(m_jobs->Submit(std::move(load.read), JobPriority::Background));
            }
            catch (const std::exception& error)
            {
                FailUnstartedLoad(*load.resource, error.what());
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
            FailUnstartedLoad(*load.resource, "resource loading stopped during shutdown");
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
}
