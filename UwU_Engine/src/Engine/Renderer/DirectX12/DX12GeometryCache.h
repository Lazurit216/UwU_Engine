#pragma once

#include "Engine/Renderer/DirectX12/DX12MeshGeometry.h"

namespace UwU_Engine
{
    class DX12GeometryCache
    {
    public:
        std::shared_ptr<const DX12MeshGeometry> Acquire(ID3D12Device* device, const MeshData& mesh);
        void CollectAfterCompletedFrame();
        void Clear();

    private:
        struct Entry
        {
            MeshData mesh;
            std::shared_ptr<const DX12MeshGeometry> geometry;
        };

        std::unordered_multimap<uint64_t, Entry> m_entries;
    };
}
