#pragma once
#include "Engine/Renderer/IDrawable.h"
#include "Engine/Renderer/DirectX12/DX12MeshGeometry.h"

namespace UwU_Engine
{
    class DX12Renderer;
    struct DX12Texture;

    class UWU_API DX12Triangle final : public IDrawable
    {
    public:
        // Init stores the renderer pointer for use in Draw().
        // The renderer must outlive this drawable.
        bool Init(DX12Renderer* renderer, const DrawableDesc& desc);
        bool IsReady() const override { return m_ready; }

        // Records the current transform and draw commands.
        // Gets the command list from the stored renderer - no raw DX12 in callers.
        void Draw() override;

        void Shutdown() override;

        void SetTransform(const ObjectTransform& t) override { m_transform = t; }
        const ObjectTransform& GetTransform() const override { return m_transform; }

    private:
        DX12Renderer* m_renderer = nullptr;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_pipeline;
        std::shared_ptr<const DX12Texture> m_texture;
        std::shared_ptr<const DX12MeshGeometry> m_geometry;
        D3D12_PRIMITIVE_TOPOLOGY m_primitiveTopology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;

        ObjectTransform m_transform;
        bool            m_ready = false;
    };
}
