#pragma once

#include <d3d12.h>
#include <wrl/client.h>

#include <compare>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace UwU_Engine
{
    struct MaterialDesc;

    struct DX12Texture
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> resource;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> srvHeap;
    };

    class DX12TextureCache
    {
    public:
        std::shared_ptr<const DX12Texture> Acquire(
            ID3D12Device& device, ID3D12GraphicsCommandList& commands, const MaterialDesc& material);
        void CollectAfterCompletedFrame();
        void Clear();

    private:
        struct TextureKey
        {
            // ResourceManager shares the immutable pixels of each decoded asset.
            // A new copy of the source data is a different texture, even at the same path.
            std::shared_ptr<const std::vector<uint8_t>> pixels;
            int width = 1;
            int height = 1;

            auto operator<=>(const TextureKey&) const = default;
        };

        struct Entry
        {
            std::shared_ptr<const DX12Texture> texture;
            Microsoft::WRL::ComPtr<ID3D12Resource> upload;
        };

        std::map<TextureKey, Entry> m_entries;
    };
}
