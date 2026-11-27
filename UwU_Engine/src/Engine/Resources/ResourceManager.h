#pragma once

#include "Engine/Core.h"
#include "Engine/Resources/Resource.h"
#include "Engine/Resources/ResourceTypes.h"
#include "Engine/Jobs/JobSystem.h"
#include "Engine/Profiling.h"

#include <deque>

namespace UwU_Engine
{
    class UWU_API ResourceManager
    {
    public:
        static ResourceManager& Instance();

        template<typename T>
        std::shared_ptr<Resource<T>> Load(const std::string& path)
        {
            if constexpr (std::is_same_v<T, MeshAsset>)
                return LoadMesh(path);
            else if constexpr (std::is_same_v<T, TextureAsset>)
                return LoadTexture(path);
            else if constexpr (std::is_same_v<T, ShaderAsset>)
                return LoadShader(path);
            else if constexpr (std::is_same_v<T, MaterialAsset>)
                return LoadMaterial(path);
            else
            {
                static_assert(std::is_same_v<T, MeshAsset>
                    || std::is_same_v<T, TextureAsset>
                    || std::is_same_v<T, ShaderAsset>
                    || std::is_same_v<T, MaterialAsset>,
                    "Unsupported resource type");
                return nullptr;
            }
        }

        template<typename T>
        std::shared_ptr<Resource<T>> LoadAsync(const std::string& path)
        {
            if constexpr (std::is_same_v<T, MeshAsset>)
                return LoadMeshAsync(path);
            else if constexpr (std::is_same_v<T, TextureAsset>)
                return LoadTextureAsync(path);
            else if constexpr (std::is_same_v<T, ShaderAsset>)
                return LoadShaderAsync(path);
            else if constexpr (std::is_same_v<T, MaterialAsset>)
                return LoadMaterialAsync(path);
            else
            {
                static_assert(std::is_same_v<T, MeshAsset>
                    || std::is_same_v<T, TextureAsset>
                    || std::is_same_v<T, ShaderAsset>
                    || std::is_same_v<T, MaterialAsset>,
                    "Unsupported resource type");
                return nullptr;
            }
        }

        std::shared_ptr<Resource<MeshAsset>> LoadMesh(const std::string& path);
        std::shared_ptr<Resource<TextureAsset>> LoadTexture(const std::string& path);
        std::shared_ptr<Resource<ShaderAsset>> LoadShader(const std::string& path);
        std::shared_ptr<Resource<MaterialAsset>> LoadMaterial(const std::string& path);

        std::shared_ptr<Resource<MeshAsset>> LoadMeshAsync(const std::string& path);
        std::shared_ptr<Resource<TextureAsset>> LoadTextureAsync(const std::string& path);
        std::shared_ptr<Resource<ShaderAsset>> LoadShaderAsync(const std::string& path);
        std::shared_ptr<Resource<MaterialAsset>> LoadMaterialAsync(const std::string& path);

        std::shared_ptr<Resource<SceneAsset>> LoadSceneAsync(const std::string& path, bool refresh = false);

        // Async requests and queue management run on the JobSystem owner thread.
        void StartAsyncLoads(JobSystem& jobs);
        void PumpAsyncLoads();
        void StopAsyncLoads(JobSystem& jobs);
        void WaitForAsyncLoads();
        void Clear();

    private:
        ResourceManager() = default;
        struct PendingLoad
        {
            std::shared_ptr<IResource> resource;
            JobSystem::Task read;
        };

        void EnqueueLoad(PendingLoad load);

        template<typename T, typename Loader>
        std::shared_ptr<Resource<T>> LoadWithCache(
            const std::string& path,
            std::unordered_map<std::string, std::shared_ptr<Resource<T>>>& cache,
            Loader&& loader,
            const char* typeName)
        {
            const std::string normalized = NormalizePath(path);
            if (normalized.empty())
                return nullptr;

            std::shared_ptr<Resource<T>> resource;
            {
                std::scoped_lock lock(m_cacheMutex);
                auto it = cache.find(normalized);
                if (it != cache.end())
                {
                    UWU_ENGINE_INFO("[ResourceManager] Reusing {} '{}'", typeName, normalized);
                    return it->second;
                }

                resource = std::make_shared<Resource<T>>(normalized);
                resource->MarkLoading();
                cache[normalized] = resource;
            }

            LoadIntoResource(resource, normalized, std::forward<Loader>(loader), typeName);
            return resource;
        }

        template<typename T, typename Loader>
        std::shared_ptr<Resource<T>> LoadWithCacheAsync(
            const std::string& path,
            std::unordered_map<std::string, std::shared_ptr<Resource<T>>>& cache,
            Loader&& loader,
            const char* typeName,
            bool refresh = false)
        {
            const std::string normalized = NormalizePath(path);
            if (normalized.empty())
                return nullptr;

            std::scoped_lock lock(m_cacheMutex);
            if (const auto it = cache.find(normalized); it != cache.end() && !refresh)
                return it->second;

            auto resource = std::make_shared<Resource<T>>(normalized);
            resource->MarkLoading();
            EnqueueLoad({ resource, [resource, loader = std::forward<Loader>(loader), typeName]()
                {
                    UWU_PROFILE_ZONE("Resource load job");
                    try
                    {
                        LoadIntoResource(resource, resource->GetPath(), loader, typeName);
                    }
                    catch (const std::exception& error)
                    {
                        resource->MarkFailed(error.what());
                        UWU_ENGINE_WARN("[ResourceManager] {} '{}' failed: {}",
                            typeName, resource->GetPath(), error.what());
                    }
                    catch (...)
                    {
                        resource->MarkFailed("unknown loader exception");
                        UWU_ENGINE_ERROR("[ResourceManager] {} '{}' failed with an unknown exception",
                            typeName, resource->GetPath());
                    }
                } });
            if (m_jobs)
                cache[normalized] = resource;
            return resource;
        }

        template<typename T, typename Loader>
        static void LoadIntoResource(
            const std::shared_ptr<Resource<T>>& resource,
            const std::string& normalized,
            Loader&& loader,
            const char* typeName)
        {
            std::string error;
            if (!std::filesystem::exists(normalized))
            {
                error = "file does not exist";
                resource->MarkFailed(error);
                UWU_ENGINE_WARN("[ResourceManager] {} '{}' failed: {}", typeName, normalized, error);
                return;
            }

            T data;
            if (loader(normalized, data, error))
            {
                resource->SetDataLoaded(std::move(data), std::filesystem::last_write_time(normalized));
                UWU_ENGINE_INFO("[ResourceManager] Loaded {} '{}'", typeName, normalized);
            }
            else
            {
                resource->MarkFailed(error);
                UWU_ENGINE_WARN("[ResourceManager] {} '{}' failed: {}", typeName, normalized, error);
            }
        }

        std::string NormalizePath(const std::string& path) const;

        std::mutex m_cacheMutex;
        std::unordered_map<std::string, std::shared_ptr<Resource<MeshAsset>>> m_meshCache;
        std::unordered_map<std::string, std::shared_ptr<Resource<TextureAsset>>> m_textureCache;
        std::unordered_map<std::string, std::shared_ptr<Resource<ShaderAsset>>> m_shaderCache;
        std::unordered_map<std::string, std::shared_ptr<Resource<MaterialAsset>>> m_materialCache;
        std::unordered_map<std::string, std::shared_ptr<Resource<SceneAsset>>> m_sceneCache;
        std::deque<PendingLoad> m_pendingLoads;
        std::vector<JobSystem::Handle> m_activeLoads;
        JobSystem* m_jobs = nullptr;
        size_t m_maxActiveLoads = 0;
    };
}
