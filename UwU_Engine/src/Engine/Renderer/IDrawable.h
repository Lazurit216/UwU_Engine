#pragma once
// Engine/Renderer/IDrawable.h
// Abstract drawable.  Sandbox and states work with IDrawable* only -
// they never need to see DX12Triangle or any command list.

#include "Engine/Core.h"
#include <map>

namespace UwU_Engine
{
    // World transform. ECS systems may also attach a camera view-projection matrix.
    struct UWU_API ObjectTransform
    {
        float x = 0.f;
        float y = 0.f;
        float z = 0.f;
        float scale = 1.f;   // uniform scale      [ 0.1 ..  5.0]
        float scaleX = 1.f;
        float scaleY = 1.f;
        float scaleZ = 1.f;
        float rotation = 0.f;   // radians, CCW
        float rotationX = 0.f;  // radians
        float rotationY = 0.f;  // radians
        float rotationZ = 0.f;  // radians
        bool useViewProjection = false;
        std::array<float, 16> viewProjection = {
            1.f, 0.f, 0.f, 0.f,
            0.f, 1.f, 0.f, 0.f,
            0.f, 0.f, 1.f, 0.f,
            0.f, 0.f, 0.f, 1.f
        };
    };

    struct Vertex
    {
        float position[3];
        float normal[3] = { 0.0f, 0.0f, 1.0f };
        float uv[2] = { 0.0f, 0.0f };
        float color[3];
    };

    enum class PrimitiveType
    {
        Line,
        Triangle,
        Quad,
        Cube,
        Box,
        Sphere,
        Plane,
        CustomMesh
    };

    struct Color4
    {
        float r = 1.0f;
        float g = 1.0f;
        float b = 1.0f;
        float a = 1.0f;
    };

    struct MeshData
    {
        PrimitiveType primitive = PrimitiveType::Triangle;
        std::string sourcePath;
        std::vector<Vertex> vertices;
        std::vector<uint32_t> indices;
    };

    struct MaterialField
    {
        std::string name;
        unsigned offset = 0;
        unsigned count = 0;
        std::array<float, 4> defaults{};
    };

    using MaterialConstants = std::array<float, 32>;

    struct MaterialLayout
    {
        std::vector<MaterialField> fields;
        std::string textureName;
    };

    struct MaterialDesc
    {
        Color4 baseColor;
        Color4 meshTint;
        bool alphaBlend = false;
        bool depthTest = true;
        bool depthWrite = true;
        std::map<std::string, std::vector<float>> parameters;
        std::wstring shaderPath = L"Assets/Shaders/Color.hlsl";
        std::string shaderSourceCode;
        std::string vertexEntry = "VS";
        std::string pixelEntry = "PS";
        std::string vertexProfile = "vs_5_0";
        std::string pixelProfile = "ps_5_0";
        std::string texturePath;
        int textureWidth = 0;
        int textureHeight = 0;
        int textureChannels = 0;
        std::shared_ptr<const std::vector<uint8_t>> texturePixels;
    };

    // CreateDrawable consumes these inputs synchronously during the current frame.
    struct DrawableDesc
    {
        const MeshData& mesh;
        const MaterialDesc& material;
    };

    class UWU_API IDrawable
    {
    public:
        virtual ~IDrawable() = default;

        virtual bool IsReady() const = 0;

        // Record draw commands for this frame.
        // Renderer internals (command list, etc.) are handled by the concrete class.
        virtual void Draw() = 0;
        virtual const MaterialLayout& GetMaterialLayout() const = 0;
        virtual void DrawPrepared(const MaterialConstants& constants) = 0;
        MaterialConstants PrepareMaterial(const MaterialDesc& material) const
        {
            MaterialConstants constants{};
            for (const auto& field : GetMaterialLayout().fields)
            {
                auto values = field.defaults;
                if (field.name == "baseColor" && field.count == 4)
                {
                    const auto& c = material.baseColor;
                    const auto& tint = material.meshTint;
                    values = { c.r * tint.r, c.g * tint.g, c.b * tint.b, c.a * tint.a };
                }
                else if (auto it = material.parameters.find(field.name); it != material.parameters.end()
                    && it->second.size() == field.count)
                    std::copy(it->second.begin(), it->second.end(), values.begin());
                std::copy_n(values.begin(), field.count, constants.begin() + field.offset);
            }
            return constants;
        }

        virtual void Shutdown() = 0;

        virtual void                   SetTransform(const ObjectTransform& t) = 0;
        virtual const ObjectTransform& GetTransform() const = 0;
    };

}
