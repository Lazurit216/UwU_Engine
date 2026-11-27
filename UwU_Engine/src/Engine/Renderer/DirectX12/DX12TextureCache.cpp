#include "uwupch.h"
#include "DX12TextureCache.h"
#include "d3dx12.h"
#include "Engine/Profiling.h"
#include "Engine/Renderer/IDrawable.h"

namespace UwU_Engine
{
    std::shared_ptr<const DX12Texture> DX12TextureCache::Acquire(
        ID3D12Device& device, ID3D12GraphicsCommandList& commands, const MaterialDesc& material)
    {
        constexpr std::array<uint8_t, 4> white{ 255, 255, 255, 255 };
        TextureKey key;
        if (material.texturePixels)
        {
            const int width = material.textureWidth;
            const int height = material.textureHeight;
            if (material.textureChannels == 4 && width > 0 && height > 0
                && width <= D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION
                && height <= D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION
                && material.texturePixels->size() == static_cast<size_t>(width) * height * 4)
            {
                key = { material.texturePixels, width, height };
            }
            else
            {
                UWU_ENGINE_WARN("[DX12TextureCache] Invalid RGBA8 texture '{}'", material.texturePath);
            }
        }

        const auto cached = m_entries.find(key);
        if (cached != m_entries.end())
            return cached->second.texture;

        UWU_PROFILE_ZONE("DX12 upload texture");
        auto texture = std::make_shared<DX12Texture>();
        const auto textureDesc = CD3DX12_RESOURCE_DESC::Tex2D(
            DXGI_FORMAT_R8G8B8A8_UNORM, key.width, key.height, 1, 1);
        const auto defaultHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
        if (FAILED(device.CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &textureDesc, D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr, IID_PPV_ARGS(texture->resource.GetAddressOf()))))
            return nullptr;

        const UINT64 uploadSize = GetRequiredIntermediateSize(texture->resource.Get(), 0, 1);
        const auto uploadHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
        const auto uploadDesc = CD3DX12_RESOURCE_DESC::Buffer(uploadSize);
        Microsoft::WRL::ComPtr<ID3D12Resource> upload;
        if (FAILED(device.CreateCommittedResource(
            &uploadHeap, D3D12_HEAP_FLAG_NONE, &uploadDesc, D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr, IID_PPV_ARGS(upload.GetAddressOf()))))
            return nullptr;

        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.NumDescriptors = 1;
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(device.CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(texture->srvHeap.GetAddressOf()))))
            return nullptr;

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Format = textureDesc.Format;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        device.CreateShaderResourceView(
            texture->resource.Get(), &srvDesc, texture->srvHeap->GetCPUDescriptorHandleForHeapStart());

        D3D12_SUBRESOURCE_DATA subresource{};
        subresource.pData = key.pixels ? key.pixels->data() : white.data();
        subresource.RowPitch = static_cast<LONG_PTR>(key.width) * 4;
        subresource.SlicePitch = subresource.RowPitch * key.height;

        // Keep both resources in the cache before recording any command that uses them.
        const auto entry = m_entries.emplace(key, Entry{ texture, std::move(upload) }).first;
        if (!UpdateSubresources<1>(&commands, texture->resource.Get(), entry->second.upload.Get(), 0, 0, 1, &subresource))
        {
            m_entries.erase(entry);
            return nullptr;
        }

        const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            texture->resource.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        commands.ResourceBarrier(1, &barrier);

        UWU_ENGINE_INFO("[DX12TextureCache] Texture upload recorded '{}' ({}x{})",
            key.pixels ? material.texturePath : "<white>", key.width, key.height);
        return texture;
    }

    void DX12TextureCache::CollectAfterCompletedFrame()
    {
        // The frame fence covers copies and draws recorded with these resources.
        for (auto it = m_entries.begin(); it != m_entries.end();)
        {
            it->second.upload.Reset();
            if (it->second.texture.use_count() == 1)
                it = m_entries.erase(it);
            else
                ++it;
        }
        UWU_PROFILE_PLOT("DX12 cached textures", static_cast<int64_t>(m_entries.size()));
    }

    void DX12TextureCache::Clear()
    {
        m_entries.clear();
    }
}
