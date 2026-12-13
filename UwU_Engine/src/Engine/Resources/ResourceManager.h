#pragma once

#include "Engine/Core.h"
#include "Engine/Resources/Resource.h"
#include "Engine/Resources/ResourceTypes.h"
#include "Engine/Jobs/JobSystem.h"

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
        std::shared_ptr<Resource<MaterialAsset>> LoadMaterialAsync(const std::string& path, bool refresh = false);

        std::shared_ptr<Resource<SceneAsset>> LoadSceneAsync(const std::string& path, bool refresh = false);

        // Async requests and queue management run on the JobSystem owner thread.
        void StartAsyncLoads(JobSystem& jobs);
        void PumpAsyncLoads();
        uint64_t MaterialGeneration() const { return m_materialGeneration; }
        void StopAsyncLoads(JobSystem& jobs);
        void WaitForAsyncLoads();
        void Clear();

    private:
        ResourceManager() = default;
        void PollMaterialFiles();
        uint64_t m_materialGeneration = 0;
        std::chrono::steady_clock::time_point m_nextMaterialPoll{};
        struct PendingLoad
        {
            std::shared_ptr<IResource> resource;
            JobSystem::Task read;
        };

        enum class LoadMode { Immediate, Queued };

        template<typename T>
        using Cache = std::unordered_map<std::string, std::shared_ptr<Resource<T>>>;

        template<typename T>
        std::shared_ptr<Resource<T>> LoadCached(const std::string& path, Cache<T>& cache,
            bool (*loader)(const std::string&, T&, std::string&), const char* typeName,
            LoadMode mode, bool refresh = false);

        static void FailUnstartedLoad(IResource& resource, const std::string& error);

        std::mutex m_cacheMutex;
        Cache<MeshAsset> m_meshCache;
        Cache<TextureAsset> m_textureCache;
        Cache<ShaderAsset> m_shaderCache;
        Cache<MaterialAsset> m_materialCache;
        Cache<SceneAsset> m_sceneCache;
        std::deque<PendingLoad> m_pendingLoads;
        std::vector<JobSystem::Handle> m_activeLoads;
        JobSystem* m_jobs = nullptr;
        size_t m_maxActiveLoads = 0;
    };
}
