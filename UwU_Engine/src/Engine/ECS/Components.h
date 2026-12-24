#pragma once

#include "Engine/Core.h"
#include "Engine/Audio/AudioSystem.h"
#include "Engine/ECS/Entity.h"
#include "Engine/Math/Math.h"
#include "Engine/Physics/PhysicsTypes.h"
#include "Engine/Renderer/IDrawable.h"
#include "Engine/Resources/Resource.h"
#include "Engine/Resources/ResourceTypes.h"
#include <algorithm>
#include <cmath>

namespace UwU_Engine
{
    struct TransformComponent
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;

        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float scaleZ = 1.0f;

        float rotationX = 0.0f;
        float rotationY = 0.0f;
        float rotationZ = 0.0f;

        [[nodiscard]] Vector3 GetPosition() const noexcept { return { x, y, z }; }
        [[nodiscard]] Vector3 GetScale() const noexcept { return { scaleX, scaleY, scaleZ }; }
        [[nodiscard]] Vector3 GetRotation() const noexcept { return { rotationX, rotationY, rotationZ }; }
        void SetRotation(const Vector3& radians) noexcept
        {
            rotationX = radians.x;
            rotationY = radians.y;
            rotationZ = radians.z;
        }
        [[nodiscard]] Vector3 GetRotationDegrees() const noexcept { return glm::degrees(GetRotation()); }
        void SetRotationDegrees(const Vector3& degrees) noexcept { SetRotation(glm::radians(degrees)); }

        __declspec(property(get = GetPosition)) Vector3 position;
        __declspec(property(get = GetScale)) Vector3 scale;
        __declspec(property(get = GetRotation, put = SetRotation)) Vector3 rotation; // Euler angles in radians (X, Y, Z).
        __declspec(property(get = GetRotationDegrees, put = SetRotationDegrees)) Vector3 rotationDegrees;
    };

    struct AudioSourceComponent : AudioPlayParams
    {
        bool autoPlay = true;
    };

    struct AudioListenerComponent
    {
        bool active = true;
    };

    struct TagComponent
    {
        std::string name;
    };

    struct MeshRendererComponent
    {
        MeshData mesh;
        // Keep the scene selection when an imported mesh replaces the live geometry.
        PrimitiveType embeddedPrimitive = PrimitiveType::Triangle;
        MaterialDesc material;
        std::string meshResourcePath;
        std::string materialResourcePath;
        bool autoCenter = false;

        // Only the visual instance moves. The asset, transform, children and
        // collider retain their original coordinates.
        [[nodiscard]] Matrix4 ApplyMeshOrigin(const Matrix4& world) const
        {
            return autoCenter && !meshResourcePath.empty()
                ? glm::translate(world, -mesh.boundsCenter) : world;
        }

        std::shared_ptr<Resource<MeshAsset>> meshResource;
        std::shared_ptr<Resource<TextureAsset>> textureResource;
        std::shared_ptr<Resource<ShaderAsset>> shaderResource;
        std::shared_ptr<Resource<MaterialAsset>> materialResource;
        std::unique_ptr<IDrawable> drawable;
        uint64_t materialGeneration = 0;
        bool drawableDirty = true;
        bool diagnosticDrawable = false;
        bool initFailedLogged = false;
        bool meshLoadFailedLogged = false;
        bool textureLoadFailedLogged = false;
        bool shaderLoadFailedLogged = false;
        bool materialLoadFailedLogged = false;
        bool meshResourceApplied = false;
        bool textureFromMesh = false;
        bool textureResourceApplied = false;
        bool shaderResourceApplied = false;
        bool materialResourceApplied = false;

        MeshRendererComponent() = default;
        MeshRendererComponent(MeshData meshData, MaterialDesc materialDesc)
            : mesh(std::move(meshData))
            , embeddedPrimitive(mesh.primitive)
            , material(std::move(materialDesc))
        {
        }

        MeshRendererComponent(const MeshRendererComponent&) = delete;
        MeshRendererComponent& operator=(const MeshRendererComponent&) = delete;

        MeshRendererComponent(MeshRendererComponent&&) noexcept = default;

        MeshRendererComponent& operator=(MeshRendererComponent&& other) noexcept
        {
            if (this == &other) return *this;

            if (drawable)
                drawable->Shutdown();

            mesh = std::move(other.mesh);
            embeddedPrimitive = other.embeddedPrimitive;
            material = std::move(other.material);
            meshResourcePath = std::move(other.meshResourcePath);
            materialResourcePath = std::move(other.materialResourcePath);
            autoCenter = other.autoCenter;
            meshResource = std::move(other.meshResource);
            textureResource = std::move(other.textureResource);
            shaderResource = std::move(other.shaderResource);
            materialResource = std::move(other.materialResource);
            drawable = std::move(other.drawable);
            materialGeneration = other.materialGeneration;
            diagnosticDrawable = other.diagnosticDrawable;
            drawableDirty = other.drawableDirty;
            initFailedLogged = other.initFailedLogged;
            meshLoadFailedLogged = other.meshLoadFailedLogged;
            textureLoadFailedLogged = other.textureLoadFailedLogged;
            shaderLoadFailedLogged = other.shaderLoadFailedLogged;
            materialLoadFailedLogged = other.materialLoadFailedLogged;
            meshResourceApplied = other.meshResourceApplied;
            textureFromMesh = other.textureFromMesh;
            textureResourceApplied = other.textureResourceApplied;
            shaderResourceApplied = other.shaderResourceApplied;
            materialResourceApplied = other.materialResourceApplied;
            return *this;
        }

        void InvalidateDrawable()
        {
            drawableDirty = true;
            initFailedLogged = false;
        }

        ~MeshRendererComponent()
        {
            if (drawable)
                drawable->Shutdown();
        }
    };

    struct HierarchyComponent
    {
        EntityId parent = kInvalidEntity;
        std::vector<EntityId> children;
    };

    struct DirectionalLightComponent
    {
        // World-space direction of the rays, independent of the entity transform.
        Vector3 direction{ 0.45f, -0.85f, 0.35f };
        Vector3 color{ 1.0f };
        float intensity = 1.0f;
    };

    struct CameraComponent
    {
        bool primary = true;
        bool orthographic = true;
        float zoom = 1.0f;
        float viewHalfWidth = 1.8f;
        float viewHalfHeight = 1.0f;
        float fovYRadians = 1.04719755f;
        float nearPlane = 0.001f;
        float farPlane = 1000.0f;

        float EffectiveFovY() const
        {
            return 2.0f * std::atan(std::tan(fovYRadians * 0.5f) / (std::max)(zoom, 0.05f));
        }
    };

    struct RigidbodyComponent
    {
        Vector3 velocity{ 0.0f, 0.0f, 0.0f };
        Vector3 acceleration{ 0.0f, 0.0f, 0.0f };
        float mass = 1.0f;
        bool useGravity = true;
        bool isStatic = false;
        float linearDamping = 0.0f;
    };

    struct ColliderComponent
    {
        ColliderType type = ColliderType::Box;
        Vector3 halfExtents{ 0.5f, 0.5f, 0.5f };
        float radius = 0.5f;
        Vector3 offset{ 0.0f, 0.0f, 0.0f };
        bool isTrigger = false;
        float bounciness = 0.0f;
        float friction = 0.2f;
    };

    struct PlayerControllerComponent
    {
        float moveSpeed = 1.4f;
        float jumpSpeed = 3.0f;

        // Runtime commands only. A jump survives frames with no physics step.
        Vector3 moveInput{ 0.0f, 0.0f, 0.0f };
        bool jumpRequested = false;
    };
}
