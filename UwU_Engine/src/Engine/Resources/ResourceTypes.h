#pragma once

#include "Engine/Renderer/IDrawable.h"

namespace UwU_Engine
{
    struct MeshMaterialData
    {
        Color4 diffuseColor;
        std::string diffuseTexturePath;
        bool hasDiffuseColor = false;
        bool hasDiffuseTexture = false;
    };

    struct MeshAsset
    {
        MeshData mesh;
        MeshMaterialData material;
    };

    struct TextureData
    {
        int width = 0;
        int height = 0;
        int channels = 0;
        std::vector<uint8_t> pixels;
    };

    struct TextureAsset
    {
        TextureData texture;
    };

    struct ShaderAsset
    {
        std::string sourceCode;
        std::map<std::string, std::filesystem::file_time_type> dependencies;
    };

    struct SceneDocument;

    struct SceneAsset
    {
        std::shared_ptr<const SceneDocument> document;
        std::vector<std::string> meshes;
        std::vector<std::string> materials;
        std::vector<std::string> textures;
        std::vector<std::string> shaders;
    };

    struct MaterialAsset
    {
        MaterialDesc material;
        std::map<std::string, std::filesystem::file_time_type> dependencies;
        bool hasBaseColor = false;
        bool hasShaderPath = false;
        bool hasTexturePath = false;
    };
}
