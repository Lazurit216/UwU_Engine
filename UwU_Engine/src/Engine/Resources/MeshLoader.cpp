#include "uwupch.h"
#include "MeshLoader.h"

#include "Engine/Resources/BinaryResourceCache.h"
#include "Engine/Profiling.h"

#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

namespace UwU_Engine
{
    namespace
    {

        std::string ResolveReferencedPath(const std::string& ownerFilePath, const std::string& referencedPath)
        {
            if (referencedPath.empty())
                return {};

            std::filesystem::path path(referencedPath);
            if (path.is_absolute())
                return path.lexically_normal().string();

            const std::filesystem::path ownerPath(ownerFilePath);
            return (ownerPath.parent_path() / path).lexically_normal().string();
        }

        std::string ResolveCachedTexturePath(const std::string& modelPath, const std::string& cachedTexturePath)
        {
            if (cachedTexturePath.empty())
                return {};

            std::filesystem::path path(cachedTexturePath);
            if (std::filesystem::exists(path))
                return path.lexically_normal().string();

            if (path.is_absolute())
                return path.lexically_normal().string();

            const std::string modelRelative = ResolveReferencedPath(modelPath, cachedTexturePath);
            if (std::filesystem::exists(modelRelative))
                return modelRelative;

            const std::filesystem::path modelFile(modelPath);
            const std::filesystem::path assetsRoot = modelFile.parent_path().parent_path().parent_path();
            const std::filesystem::path textureByName = assetsRoot / "Textures" / path.filename();
            if (std::filesystem::exists(textureByName))
                return textureByName.lexically_normal().string();

            return modelRelative;
        }

        // A single object owns its local origin. For a merged model, retain
        // the coordinate system of the closest ancestor shared by its meshes.
        const aiNode* FindModelRoot(const aiNode& node)
        {
            if (node.mNumMeshes != 0)
                return &node;

            const aiNode* root = nullptr;
            for (unsigned i = 0; i < node.mNumChildren; ++i)
            {
                const auto* child = FindModelRoot(*node.mChildren[i]);
                if (!child) continue;
                if (root) return &node;
                root = child;
            }
            return root;
        }

        void AppendMeshes(const aiScene& scene, const aiNode& node, const aiMatrix4x4& toModel,
            MeshData& mesh, unsigned& materialIndex)
        {
            aiMatrix3x3 normals(toModel);
            const float determinant = normals.Determinant();
            if (determinant != 0.0f)
                normals.Inverse().Transpose();

            for (unsigned part = 0; part < node.mNumMeshes; ++part)
            {
                const aiMesh& source = *scene.mMeshes[node.mMeshes[part]];
                if (!source.HasPositions()) continue;
                if (materialIndex == UINT_MAX)
                    materialIndex = source.mMaterialIndex;

                const auto offset = static_cast<uint32_t>(mesh.vertices.size());
                for (unsigned i = 0; i < source.mNumVertices; ++i)
                {
                    const auto p = toModel * source.mVertices[i];
                    Vertex vertex{};
                    vertex.position[0] = p.x;
                    vertex.position[1] = p.y;
                    vertex.position[2] = p.z;
                    if (source.HasNormals())
                    {
                        auto n = normals * source.mNormals[i];
                        n.NormalizeSafe();
                        vertex.normal[0] = n.x;
                        vertex.normal[1] = n.y;
                        vertex.normal[2] = n.z;
                    }
                    if (source.HasTextureCoords(0))
                    {
                        vertex.uv[0] = source.mTextureCoords[0][i].x;
                        vertex.uv[1] = source.mTextureCoords[0][i].y;
                    }
                    vertex.color[0] = vertex.color[1] = vertex.color[2] = 1.0f;
                    mesh.vertices.push_back(vertex);
                }

                for (unsigned i = 0; i < source.mNumFaces; ++i)
                {
                    const auto& face = source.mFaces[i];
                    if (face.mNumIndices != 3) continue;
                    mesh.indices.push_back(offset + face.mIndices[0]);
                    mesh.indices.push_back(offset + face.mIndices[determinant < 0 ? 2 : 1]);
                    mesh.indices.push_back(offset + face.mIndices[determinant < 0 ? 1 : 2]);
                }
            }

            for (unsigned i = 0; i < node.mNumChildren; ++i)
            {
                const auto& child = *node.mChildren[i];
                AppendMeshes(scene, child, toModel * child.mTransformation, mesh, materialIndex);
            }
        }

        void ScaleAboutOrigin(MeshData& mesh)
        {
            // Preserve the engine's unit-size convention without moving local (0,0,0).
            const auto& first = mesh.vertices.front().position;
            Vector3 lo{ first[0], first[1], first[2] }, hi = lo;
            for (const auto& vertex : mesh.vertices)
            {
                const auto& p = vertex.position;
                const Vector3 point{ p[0], p[1], p[2] };
                lo = glm::min(lo, point);
                hi = glm::max(hi, point);
            }

            const auto extent = hi - lo;
            const float largest = (std::max)({ extent.x, extent.y, extent.z });
            if (largest <= 0.0f) return;
            const float scale = 1.0f / largest;
            mesh.boundsCenter = (lo + hi) * (0.5f * scale);
            for (auto& vertex : mesh.vertices)
                for (float& coordinate : vertex.position)
                    coordinate *= scale;
        }

        void ApplyAssimpMaterial(
            const aiScene* scene,
            unsigned int materialIndex,
            const std::string& modelPath,
            MeshAsset& out)
        {
            if (!scene || materialIndex >= scene->mNumMaterials)
                return;

            const aiMaterial* material = scene->mMaterials[materialIndex];
            if (!material)
                return;

            aiColor4D diffuseColor;
            if (AI_SUCCESS == aiGetMaterialColor(material, AI_MATKEY_COLOR_DIFFUSE, &diffuseColor))
            {
                out.material.diffuseColor = Color4{
                    diffuseColor.r,
                    diffuseColor.g,
                    diffuseColor.b,
                    diffuseColor.a
                };
                out.material.hasDiffuseColor = true;
            }

            aiString diffuseTexturePath;
            if (AI_SUCCESS == material->GetTexture(aiTextureType_DIFFUSE, 0, &diffuseTexturePath))
            {
                out.material.diffuseTexturePath = ResolveReferencedPath(modelPath, diffuseTexturePath.C_Str());
                out.material.hasDiffuseTexture = !out.material.diffuseTexturePath.empty();
                UWU_ENGINE_INFO("[MeshLoader] Material texture '{}'", out.material.diffuseTexturePath);
            }
        }
    }

    bool MeshLoader::Load(const std::string& path, MeshAsset& out, std::string& error)
    {
        UWU_PROFILE_ZONE("Load mesh");
        const std::string cachePath = BinaryResourceCache::MeshCachePath(path);
        bool cacheIsFresh = BinaryResourceCache::IsFresh(path, cachePath);

        std::filesystem::path companionMaterialPath(path);
        companionMaterialPath.replace_extension(".mtl");
        if (cacheIsFresh
            && std::filesystem::exists(companionMaterialPath)
            && std::filesystem::last_write_time(cachePath) < std::filesystem::last_write_time(companionMaterialPath))
        {
            cacheIsFresh = false;
        }

        if (cacheIsFresh)
        {
            std::string cacheError;
            if (BinaryResourceCache::LoadMesh(cachePath, out, cacheError))
            {
                out.mesh.sourcePath = path;
                if (out.material.hasDiffuseTexture)
                    out.material.diffuseTexturePath = ResolveCachedTexturePath(path, out.material.diffuseTexturePath);
                UWU_ENGINE_INFO("[MeshLoader] Loaded mesh binary cache '{}'", cachePath);
                return true;
            }

            UWU_ENGINE_WARN("[MeshLoader] Mesh binary cache '{}' failed: {}", cachePath, cacheError);
        }

        Assimp::Importer importer;
        const aiScene* scene = importer.ReadFile(
            path,
            aiProcess_Triangulate
            | aiProcess_GenSmoothNormals
            | aiProcess_JoinIdenticalVertices
            | aiProcess_ImproveCacheLocality
            | aiProcess_FlipUVs);

        if (!scene || !scene->mRootNode || !scene->HasMeshes())
        {
            error = importer.GetErrorString();
            if (error.empty())
                error = "file contains no meshes";
            return false;
        }

        MeshData mesh;
        mesh.primitive = PrimitiveType::CustomMesh;
        mesh.sourcePath = path;

        unsigned selectedMaterialIndex = UINT_MAX;
        // The entity supplies the object's placement. Bake only descendant
        // transforms, including repeated instances of the same mesh.
        if (const auto* root = FindModelRoot(*scene->mRootNode))
            AppendMeshes(*scene, *root, aiMatrix4x4{}, mesh, selectedMaterialIndex);

        if (mesh.vertices.empty() || mesh.indices.empty())
        {
            error = "loaded scene has no renderable triangles";
            return false;
        }

        ScaleAboutOrigin(mesh);
        out.mesh = std::move(mesh);
        ApplyAssimpMaterial(scene, selectedMaterialIndex, path, out);

        std::string cacheError;
        if (!BinaryResourceCache::SaveMesh(cachePath, out, cacheError))
            UWU_ENGINE_WARN("[MeshLoader] Cannot save mesh binary cache '{}': {}", cachePath, cacheError);

        UWU_ENGINE_INFO("[MeshLoader] Loaded mesh '{}' ({} vertices, {} indices)",
            path, out.mesh.vertices.size(), out.mesh.indices.size());
        return true;
    }
}
