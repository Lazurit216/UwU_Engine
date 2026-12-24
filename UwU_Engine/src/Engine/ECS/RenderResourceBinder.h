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

        static void SetMeshSource(MeshRendererComponent& mesh, std::string path)
        {
            if (mesh.textureFromMesh)
                SetTexturePath(mesh, {});
            mesh.material.meshTint = Color4{};
            mesh.meshResourcePath = std::move(path);
            mesh.meshResource.reset();
            mesh.meshResourceApplied = false;
            mesh.meshLoadFailedLogged = false;
            if (mesh.meshResourcePath.empty())
            {
                // Legacy external meshes have no recorded primitive to restore.
                if (mesh.embeddedPrimitive == PrimitiveType::CustomMesh)
                    mesh.embeddedPrimitive = PrimitiveType::Box;
                mesh.mesh = MeshFactory::CreatePrimitive(mesh.embeddedPrimitive);
            }
            mesh.InvalidateDrawable();
        }

        Status Update(EntityId entity, MeshRendererComponent& mesh) const
        {
            auto& resources = ResourceManager::Instance();
            if (mesh.materialGeneration != resources.MaterialGeneration())
            {
                mesh.materialGeneration = resources.MaterialGeneration();
                auto refresh = [&](auto& current, const auto& path, bool& applied, bool& failed)
                {
                    if (!current || path.empty()) return;
                    using Asset = std::decay_t<decltype(current->GetData())>;
                    auto latest = resources.LoadAsync<Asset>(std::filesystem::path(path).string());
                    if (latest == current) return;
                    current = std::move(latest);
                    applied = failed = false;
                    mesh.InvalidateDrawable();
                };
                refresh(mesh.materialResource, mesh.materialResourcePath, mesh.materialResourceApplied, mesh.materialLoadFailedLogged);
                refresh(mesh.shaderResource, mesh.material.shaderPath, mesh.shaderResourceApplied, mesh.shaderLoadFailedLogged);
                refresh(mesh.textureResource, mesh.material.texturePath, mesh.textureResourceApplied, mesh.textureLoadFailedLogged);
            }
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

            if (mesh.materialLoadFailedLogged || mesh.shaderLoadFailedLogged || mesh.textureLoadFailedLogged)
                return Status::Unavailable;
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
            mesh.material.baseColor = asset.material.baseColor;
            mesh.material.alphaBlend = asset.material.alphaBlend;
            mesh.material.depthTest = asset.material.depthTest;
            mesh.material.depthWrite = asset.material.depthWrite;
            mesh.material.parameters = asset.material.parameters;

            SetShaderPath(mesh, asset.material.shaderPath);

            if (!asset.hasTexturePath && mesh.meshResource && mesh.meshResource->IsLoaded())
                SetTexturePath(mesh, mesh.meshResource->GetData().material.diffuseTexturePath, true);
            else
                SetTexturePath(mesh, asset.material.texturePath);

            mesh.material.vertexEntry = asset.material.vertexEntry;
            mesh.material.pixelEntry = asset.material.pixelEntry;
            mesh.material.vertexProfile = asset.material.vertexProfile;
            mesh.material.pixelProfile = asset.material.pixelProfile;

        }

        void ApplyMeshAsset(MeshRendererComponent& mesh, const MeshAsset& asset) const
        {
            mesh.mesh = asset.mesh;

            // ApplyMaterialAsset selects the texture once an explicit material is ready.
            // Don't queue a stale exporter path while that material is still loading.
            const bool useMeshTexture = mesh.materialResourcePath.empty()
                || (mesh.materialResourceApplied && mesh.materialResource && !mesh.materialResource->GetData().hasTexturePath);
            if (useMeshTexture && mesh.material.texturePath.empty() && asset.material.hasDiffuseTexture)
            {
                SetTexturePath(mesh, asset.material.diffuseTexturePath, true);
            }

            mesh.material.meshTint = asset.material.hasDiffuseColor ? asset.material.diffuseColor : Color4{};
        }

        static void SetTexturePath(MeshRendererComponent& mesh, const std::string& texturePath, bool fromMesh = false)
        {
            mesh.textureFromMesh = fromMesh;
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
