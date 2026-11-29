#include "uwupch.h"
#include "PhysicsDebugRenderSystem.h"

#include "Engine/ECS/TransformHierarchy.h"
#include "Engine/Renderer/MeshGeometry.h"
#include "Engine/Resources/ResourceManager.h"
#include "Engine/Profiling.h"

namespace UwU_Engine
{
    void PhysicsDebugRenderSystem::SetShaderPath(std::wstring shaderPath)
    {
        if (shaderPath != m_shaderPath)
        {
            m_shaderPath = std::move(shaderPath);
            Shutdown();
        }
    }

    void PhysicsDebugRenderSystem::Render(World& world, IRenderer* renderer)
    {
        if (!m_visible || !renderer || !renderer->IsReady())
            return;

        UWU_PROFILE_ZONE("Physics debug render");
        if (!m_shader)
            m_shader = ResourceManager::Instance().LoadAsync<ShaderAsset>(std::filesystem::path(m_shaderPath).string());

        if (!m_shader || !m_shader->IsLoaded())
            return;

        const CameraViewData camera = BuildCameraView(world, renderer);
        world.ForEach<TransformComponent, ColliderComponent>(
            [this, renderer, &world, &camera](EntityId entity, TransformComponent& transform, ColliderComponent& collider)
            {
                auto& shape = m_shapes[collider.type == ColliderType::Sphere][collider.isTrigger];
                if (!shape)
                    shape = CreateShape(*renderer, collider);
                if (!shape)
                    return;

                const TransformComponent worldTransform = BuildWorldTransform(world, entity, transform);
                shape->SetTransform(BuildTransform(worldTransform, collider, camera));
                shape->Draw();
            });
    }

    void PhysicsDebugRenderSystem::Shutdown()
    {
        for (auto& variants : m_shapes)
            for (auto& shape : variants)
                if (shape)
                {
                    shape->Shutdown();
                    shape.reset();
                }
        m_shader.reset();
    }

    std::unique_ptr<IDrawable> PhysicsDebugRenderSystem::CreateShape(IRenderer& renderer, const ColliderComponent& collider) const
    {
        UWU_PROFILE_ZONE("GPU debug drawable finalize");
        const Color4 color = collider.isTrigger
            ? Color4{ 1.0f, 0.65f, 0.10f, 1.0f }
            : collider.type == ColliderType::Sphere
                ? Color4{ 0.20f, 0.95f, 1.0f, 1.0f }
                : Color4{ 0.35f, 1.0f, 0.35f, 1.0f };

        const MeshData mesh = collider.type == ColliderType::Sphere
            ? MeshFactory::CreateSphereWire(0.0f, 0.0f, 0.0f, 1.0f, color)
            : MeshFactory::CreateAabbWire(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, color);
        MaterialDesc material;
        material.baseColor = color;
        material.shaderPath = m_shaderPath;
        material.shaderSourceCode = m_shader->GetData().sourceCode;

        return renderer.CreateDrawable({ mesh, material });
    }

    ObjectTransform PhysicsDebugRenderSystem::BuildTransform(
        const TransformComponent& transform,
        const ColliderComponent& collider,
        const CameraViewData& camera) const
    {
        const Vector3 center = PhysicsSystem::ComputeWorldCenter(transform, collider);

        ObjectTransform objectTransform;
        objectTransform.x = center.x;
        objectTransform.y = center.y;
        objectTransform.z = center.z;
        if (collider.type == ColliderType::Sphere)
            objectTransform.scale = PhysicsSystem::ComputeWorldSphereRadius(transform, collider);
        else
        {
            objectTransform.scaleX = collider.halfExtents.x * std::abs(transform.scaleX);
            objectTransform.scaleY = collider.halfExtents.y * std::abs(transform.scaleY);
            objectTransform.scaleZ = collider.halfExtents.z * std::abs(transform.scaleZ);
            objectTransform.rotationX = transform.rotationX;
            objectTransform.rotationY = transform.rotationY;
            objectTransform.rotationZ = transform.rotationZ;
        }

        if (camera.enabled)
        {
            objectTransform.useViewProjection = true;
            objectTransform.viewProjection = camera.viewProjection;
        }

        return objectTransform;
    }
}
