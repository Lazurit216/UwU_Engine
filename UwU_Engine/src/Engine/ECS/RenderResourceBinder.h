#pragma once

#include "Engine/Core.h"
#include "Engine/ECS/Components.h"
#include "Engine/Renderer/MeshGeometry.h"
#include "Engine/Resources/ResourceManager.h"

namespace UwU_Engine
{
    class RenderResourceBinder
    {
    public:
        enum class Status { Pending, Ready, Unavailable };

        Status Update(EntityId entity, MeshRendererComponent& mesh) const
        {
            UpdateMaterial(entity, mesh);
            UpdateMesh(entity, mesh);
            UpdateTexture(entity, mesh);
            UpdateShader(entity, mesh);
            // Only the render thread commits successes and fallbacks to the component.
            // A worker finishing mid-pass must not publish a partially bound scene.
            if ((mesh.materialResource && !mesh.materialResourceApplied && !mesh.materialLoadFailedLogged)
                || (mesh.meshResource && !mesh.meshResourceApplied && !mesh.meshLoadFailedLogged)
                || (mesh.textureResource && !mesh.textureResourceApplied && !mesh.textureLoadFailedLogged)
                || (mesh.shaderResource && !mesh.shaderResourceApplied && !mesh.shaderLoadFailedLogged))
                return Status::Pending;

            if (mesh.mesh.vertices.empty() || (!mesh.material.shaderPath.empty()
                && !mesh.shaderResourceApplied && mesh.material.shaderSourceCode.empty()))
                return Status::Unavailable;
            return Status::Ready;
        }

    private:
        void UpdateMaterial(EntityId entity, MeshRendererComponent& mesh) const
        {
            if (mesh.materialResourceApplied || mesh.materialLoadFailedLogged || mesh.materialResourcePath.empty())
                return;

            auto& resources = ResourceManager::Instance();
            if (!mesh.materialResource)
                mesh.materialResource = resources.LoadAsync<MaterialAsset>(mesh.materialResourcePath);

            if (!mesh.materialResource)
                return;

            if (mesh.materialResource->IsLoaded())
            {
                ApplyMaterialAsset(mesh, mesh.materialResource->GetData());
                mesh.InvalidateDrawable();
                mesh.materialResourceApplied = true;
                return;
            }

            if (mesh.materialResource->IsFailed())
            {
                UWU_ENGINE_WARN("[RenderResourceBinder] Entity {} material resource '{}' is unavailable: {}",
                    entity, mesh.materialResourcePath, mesh.materialResource->GetError());
                mesh.materialLoadFailedLogged = true;
            }
        }

        void UpdateMesh(EntityId entity, MeshRendererComponent& mesh) const
        {
            if (mesh.meshResourceApplied || mesh.meshLoadFailedLogged || mesh.meshResourcePath.empty())
                return;

            auto& resources = ResourceManager::Instance();
            if (!mesh.meshResource)
                mesh.meshResource = resources.LoadAsync<MeshAsset>(mesh.meshResourcePath);

            if (!mesh.meshResource)
                return;

            if (mesh.meshResource->IsLoaded())
            {
                ApplyMeshAsset(mesh, mesh.meshResource->GetData());
                mesh.meshResourceApplied = true;
                mesh.meshLoadFailedLogged = false;
                mesh.InvalidateDrawable();
                return;
            }

            if (mesh.meshResource->IsFailed())
            {
                UWU_ENGINE_WARN("[RenderResourceBinder] Entity {} mesh resource '{}' is unavailable: {}",
                    entity, mesh.meshResourcePath, mesh.meshResource->GetError());
                mesh.meshLoadFailedLogged = true;
                if (mesh.mesh.vertices.empty())
                {
                    mesh.mesh = MeshFactory::CreateTriangle(0.35f, Color4{ 0.70f, 0.70f, 0.72f, 1.0f });
                    mesh.InvalidateDrawable();
                }
            }
        }

        void UpdateTexture(EntityId entity, MeshRendererComponent& mesh) const
        {
            if (mesh.textureResourceApplied || mesh.textureLoadFailedLogged || mesh.material.texturePath.empty())
                return;

            auto& resources = ResourceManager::Instance();
            if (!mesh.textureResource)
                mesh.textureResource = resources.LoadAsync<TextureAsset>(mesh.material.texturePath);

            if (!mesh.textureResource)
                return;

            if (mesh.textureResource->IsLoaded())
            {
                const auto& texture = mesh.textureResource->GetData().texture;
                mesh.material.textureWidth = texture.width;
                mesh.material.textureHeight = texture.height;
                mesh.material.textureChannels = texture.channels;
                mesh.material.texturePixels = { mesh.textureResource, &texture.pixels };
                mesh.textureResourceApplied = true;
                mesh.textureLoadFailedLogged = false;
                mesh.InvalidateDrawable();
                return;
            }

            if (mesh.textureResource->IsFailed())
            {
                UWU_ENGINE_WARN("[RenderResourceBinder] Entity {} texture resource '{}' is unavailable: {}",
                    entity, mesh.material.texturePath, mesh.textureResource->GetError());
                mesh.textureLoadFailedLogged = true;
            }
        }

        void UpdateShader(EntityId entity, MeshRendererComponent& mesh) const
        {
            if (mesh.shaderResourceApplied || mesh.shaderLoadFailedLogged || mesh.material.shaderPath.empty())
                return;

            if (!mesh.shaderResource)
            {
                const auto path = std::filesystem::path(mesh.material.shaderPath).string();
                mesh.shaderResource = ResourceManager::Instance().LoadAsync<ShaderAsset>(path);
            }

            if (!mesh.shaderResource)
                return;

            if (mesh.shaderResource->IsLoaded())
            {
                mesh.material.shaderSourceCode = mesh.shaderResource->GetData().sourceCode;
                mesh.shaderResourceApplied = true;
                mesh.shaderLoadFailedLogged = false;
                mesh.InvalidateDrawable();
                return;
            }

            if (mesh.shaderResource->IsFailed())
            {
                UWU_ENGINE_WARN("[RenderResourceBinder] Entity {} shader resource '{}' is unavailable: {}",
                    entity, mesh.shaderResource->GetPath(), mesh.shaderResource->GetError());
                mesh.shaderLoadFailedLogged = true;
            }
        }

        void ApplyMaterialAsset(MeshRendererComponent& mesh, const MaterialAsset& asset) const
        {
            if (asset.hasBaseColor)
            {
                mesh.material.baseColor = asset.material.baseColor;
                if (mesh.meshResourcePath.empty())
                    ApplyMaterialColor(mesh.mesh, mesh.material.baseColor);
            }

            if (asset.hasShaderPath)
                SetShaderPath(mesh, asset.material.shaderPath);

            if (asset.hasTexturePath)
            {
                SetTexturePath(mesh, asset.material.texturePath);
            }
            else
            {
                SetTexturePath(mesh, {});
            }

            mesh.material.vertexEntry = asset.material.vertexEntry;
            mesh.material.pixelEntry = asset.material.pixelEntry;
            mesh.material.vertexProfile = asset.material.vertexProfile;
            mesh.material.pixelProfile = asset.material.pixelProfile;

            if (mesh.meshResource && mesh.meshResource->IsLoaded())
                mesh.meshResourceApplied = false;
        }

        void ApplyMeshAsset(MeshRendererComponent& mesh, const MeshAsset& asset) const
        {
            mesh.mesh = asset.mesh;

            if (mesh.material.texturePath.empty() && asset.material.hasDiffuseTexture)
            {
                SetTexturePath(mesh, asset.material.diffuseTexturePath);
            }

            ApplyMaterialColor(mesh.mesh, GetEffectiveColor(mesh.material.baseColor, asset.material));
        }

        Color4 GetEffectiveColor(const Color4& baseColor, const MeshMaterialData& meshMaterial) const
        {
            if (!meshMaterial.hasDiffuseColor)
                return baseColor;

            return Color4{
                baseColor.r * meshMaterial.diffuseColor.r,
                baseColor.g * meshMaterial.diffuseColor.g,
                baseColor.b * meshMaterial.diffuseColor.b,
                baseColor.a * meshMaterial.diffuseColor.a
            };
        }

        void ApplyMaterialColor(MeshData& mesh, const Color4& color) const
        {
            for (Vertex& vertex : mesh.vertices)
            {
                vertex.color[0] = color.r;
                vertex.color[1] = color.g;
                vertex.color[2] = color.b;
            }
        }

        void SetTexturePath(MeshRendererComponent& mesh, const std::string& texturePath) const
        {
            if (mesh.material.texturePath == texturePath)
                return;

            mesh.material.texturePath = texturePath;
            mesh.material.textureWidth = 0;
            mesh.material.textureHeight = 0;
            mesh.material.textureChannels = 0;
            mesh.material.texturePixels.reset();
            mesh.textureResource.reset();
            mesh.textureResourceApplied = false;
            mesh.textureLoadFailedLogged = false;
            mesh.InvalidateDrawable();
        }

        void SetShaderPath(MeshRendererComponent& mesh, const std::wstring& shaderPath) const
        {
            if (mesh.material.shaderPath == shaderPath)
                return;

            mesh.material.shaderPath = shaderPath;
            mesh.material.shaderSourceCode.clear();
            mesh.shaderResource.reset();
            mesh.shaderResourceApplied = false;
            mesh.shaderLoadFailedLogged = false;
            mesh.InvalidateDrawable();
        }
    };
}
