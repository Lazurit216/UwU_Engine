#include "uwupch.h"
#include "DX12Triangle.h"
#include "Engine/Renderer/DirectX12/DX12Renderer.h"
#include "Engine/Renderer/DirectX12/d3dx12.h"
#include "Engine/Profiling.h"

using namespace Microsoft::WRL;
using namespace DirectX;

namespace UwU_Engine
{
    bool DX12Triangle::Init(DX12Renderer* renderer, const DrawableDesc& desc)
    {
        if (!renderer || !renderer->IsReady())
        {
            UWU_ENGINE_ERROR("[DX12Triangle] Renderer is null or not ready");
            return false;
        }
        m_renderer = renderer;
        const bool lines = desc.mesh.primitive == PrimitiveType::Line;
        m_primitiveTopology = lines ? D3D_PRIMITIVE_TOPOLOGY_LINELIST : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        m_pipeline = renderer->AcquirePipeline(desc.material,
            lines ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
        if (!m_pipeline)
            return false;
        m_geometry = renderer->AcquireGeometry(desc.mesh);
        if (!m_geometry)
        {
            UWU_ENGINE_ERROR("[DX12Triangle] Geometry failed");
            return false;
        }
        m_texture = renderer->AcquireTexture(desc.material);
        if (!m_texture)
        {
            UWU_ENGINE_ERROR("[DX12Triangle] Texture failed");
            return false;
        }

        m_ready = true;
        return true;
    }

    void DX12Triangle::Draw()
    {
        if (!m_ready || !m_renderer)
        {
            UWU_ENGINE_ERROR("[DX12Triangle] Renderer doesn't exist or app don't ready");
            return;
        }
        const float scaleX = m_transform.scale * m_transform.scaleX;
        const float scaleY = m_transform.scale * m_transform.scaleY;
        const float scaleZ = m_transform.scale * m_transform.scaleZ;
        const float rotationZ = m_transform.rotation + m_transform.rotationZ;

        XMMATRIX world =
            XMMatrixScaling(scaleX, scaleY, scaleZ)
            * XMMatrixRotationRollPitchYaw(m_transform.rotationX, m_transform.rotationY, rotationZ)
            * XMMatrixTranslation(m_transform.x, m_transform.y, m_transform.z);

        XMMATRIX finalTransform = world;
        if (m_transform.useViewProjection)
        {
            XMFLOAT4X4 viewProjectionData;
            for (int row = 0; row < 4; ++row)
            {
                for (int column = 0; column < 4; ++column)
                    viewProjectionData.m[row][column] = m_transform.viewProjection[row * 4 + column];
            }
            finalTransform = world * XMLoadFloat4x4(&viewProjectionData);
        }
        else
        {
            const float width = static_cast<float>(m_renderer->GetWidth());
            const float height = static_cast<float>(m_renderer->GetHeight());
            const float aspect = height > 0.0f ? width / height : 1.0f;
            finalTransform = world * XMMatrixOrthographicLH(2.0f * aspect, 2.0f, 0.0f, 1.0f);
        }

        // Fetch the live command list from the renderer
        ID3D12GraphicsCommandList* cmd = m_renderer->GetCommandList();

        cmd->SetPipelineState(m_pipeline.Get());
        cmd->SetGraphicsRootSignature(m_renderer->m_rootSignature.Get());
        ID3D12DescriptorHeap* descriptorHeaps[] = { m_texture->srvHeap.Get() };
        cmd->SetDescriptorHeaps(1, descriptorHeaps);
        cmd->SetGraphicsRoot32BitConstants(0, 16, &finalTransform, 0);
        cmd->SetGraphicsRootDescriptorTable(1, m_texture->srvHeap->GetGPUDescriptorHandleForHeapStart());
        cmd->IASetPrimitiveTopology(m_primitiveTopology);
        const auto& vertexBufferView = m_geometry->GetVertexBufferView();
        const auto& indexBufferView = m_geometry->GetIndexBufferView();
        cmd->IASetVertexBuffers(0, 1, &vertexBufferView);
        cmd->IASetIndexBuffer(&indexBufferView);
        cmd->DrawIndexedInstanced(m_geometry->GetIndexCount(), 1, 0, 0, 0);
    }

    void DX12Triangle::Shutdown()
    {
        m_pipeline.Reset();
        m_geometry.reset();
        m_texture.reset();
        m_renderer = nullptr;
        m_ready = false;
    }
}
