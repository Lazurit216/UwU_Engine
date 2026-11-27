#include "uwupch.h"
#include "DX12GeometryCache.h"
#include "Engine/Profiling.h"

#include <bit>
#include <cstring>

namespace UwU_Engine
{
    namespace
    {
        uint64_t HashGeometry(const MeshData& mesh)
        {
            uint64_t hash = 14695981039346656037ull;
            const auto mix = [&hash](uint64_t value)
            {
                hash = (hash ^ value) * 1099511628211ull;
            };
            mix(static_cast<uint64_t>(mesh.primitive));
            mix(mesh.vertices.size());
            mix(mesh.indices.size());

            for (const auto& vertex : mesh.vertices)
            {
                for (const float value : vertex.position)
                    mix(std::bit_cast<uint32_t>(value));
                for (const float value : vertex.normal)
                    mix(std::bit_cast<uint32_t>(value));
                for (const float value : vertex.color)
                    mix(std::bit_cast<uint32_t>(value));
                for (const float value : vertex.uv)
                    mix(std::bit_cast<uint32_t>(value));
            }
            for (const uint32_t index : mesh.indices)
                mix(index);

            return hash;
        }

        bool SameVertex(const Vertex& a, const Vertex& b)
        {
            return std::memcmp(a.position, b.position, sizeof(a.position)) == 0
                && std::memcmp(a.normal, b.normal, sizeof(a.normal)) == 0
                && std::memcmp(a.color, b.color, sizeof(a.color)) == 0
                && std::memcmp(a.uv, b.uv, sizeof(a.uv)) == 0;
        }

        bool SameGeometry(const MeshData& a, const MeshData& b)
        {
            return a.primitive == b.primitive
                && a.indices == b.indices
                && std::equal(a.vertices.begin(), a.vertices.end(), b.vertices.begin(), b.vertices.end(), SameVertex);
        }
    }

    std::shared_ptr<const DX12MeshGeometry> DX12GeometryCache::Acquire(ID3D12Device* device, const MeshData& mesh)
    {
        const uint64_t hash = HashGeometry(mesh);
        const auto [begin, end] = m_entries.equal_range(hash);
        for (auto it = begin; it != end; ++it)
        {
            // The hash selects candidates only. Compare the data to resolve collisions.
            if (SameGeometry(it->second.mesh, mesh))
                return it->second.geometry;
        }

        UWU_PROFILE_ZONE("DX12 create geometry");
        auto geometry = std::make_shared<DX12MeshGeometry>();
        if (!geometry->Create(device, mesh))
            return nullptr;

        m_entries.emplace(hash, Entry{ mesh, geometry });
        return geometry;
    }

    void DX12GeometryCache::CollectAfterCompletedFrame()
    {
        // Keep the buffers alive through the last draw that used them.
        std::erase_if(m_entries, [](const auto& item) { return item.second.geometry.use_count() == 1; });
        UWU_PROFILE_PLOT("DX12 cached geometries", static_cast<int64_t>(m_entries.size()));
    }

    void DX12GeometryCache::Clear()
    {
        m_entries.clear();
    }
}
