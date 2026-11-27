#pragma once

#include "Engine/Core.h"
#include "Engine/ECS/CameraView.h"
#include "Engine/ECS/Components.h"
#include "Engine/ECS/RenderResourceBinder.h"
#include "Engine/ECS/SpatialGrid.h"
#include "Engine/ECS/System.h"
#include "Engine/ECS/TransformHierarchy.h"
#include "Engine/Renderer/IRenderer.h"
#include "Engine/Profiling.h"

#include <chrono>
#include <deque>

namespace UwU_Engine
{
    class UWU_API RenderSystem final : public ISystem
    {
    public:
        void Update(World& /*world*/, float /*dt*/) override {}

        bool IsSpatialCullingEnabled() const { return m_spatialCullingEnabled; }
        void SetSpatialCullingEnabled(bool enabled) { m_spatialCullingEnabled = enabled; }

        bool Render(World& world, IRenderer* renderer)
        {
            if (!renderer || !renderer->IsReady())
                return false;

            UWU_PROFILE_ZONE("Scene mesh render");
            const CameraViewData camera = FindActiveCamera(world, renderer);
            const bool useSpatialCulling = m_spatialCullingEnabled
                && camera.enabled
                && camera.camera.orthographic
                && std::abs(camera.transform.rotationX) < 0.0001f
                && std::abs(camera.transform.rotationY) < 0.0001f
                && std::abs(camera.transform.rotationZ) < 0.0001f;

            std::unordered_set<EntityId> visibleEntities;
            if (useSpatialCulling)
            {
                {
                    UWU_PROFILE_ZONE("Scene spatial grid");
                    m_spatialGrid.Clear();

                    world.ForEach<TransformComponent, MeshRendererComponent>(
                        [this, &world](EntityId entity, TransformComponent& transform, MeshRendererComponent& mesh)
                        {
                            const ObjectTransform worldTransform = ToObjectTransform(world, entity, transform);
                            m_spatialGrid.Insert(entity, ComputeBounds(mesh.mesh, worldTransform));
                        });
                }
                {
                    UWU_PROFILE_ZONE("Scene culling query");
                    const auto visible = m_spatialGrid.Query(camera.visibleBounds);
                    visibleEntities.insert(visible.begin(), visible.end());
                }
            }
            else if (!m_spatialGrid.Empty())
            {
                m_spatialGrid.Clear();
            }

            {
                UWU_PROFILE_ZONE("Scene resource binding");
                m_hasPendingResources = false;
                world.ForEach<TransformComponent, MeshRendererComponent>(
                    [this, useSpatialCulling, &visibleEntities](EntityId entity, TransformComponent&, MeshRendererComponent& mesh)
                    {
                        if (useSpatialCulling && !visibleEntities.contains(entity))
                            return;

                        const bool ready = m_resourceBinder.Update(entity, mesh);
                        m_hasPendingResources |= RenderResourceBinder::HasPendingResources(mesh);
                        if (ready && mesh.drawableDirty && !mesh.initFailedLogged
                            && m_queuedDrawables.insert(entity).second)
                            m_drawableQueue.push_back(entity);
                    });
            }

            const bool creationAttempted = PumpDrawableQueue(world, *renderer);

            int64_t drawCalls = 0;
            {
                UWU_PROFILE_ZONE("Scene draw commands");
                world.ForEach<TransformComponent, MeshRendererComponent>(
                    [this, &world, &camera, useSpatialCulling, &visibleEntities, &drawCalls](EntityId entity, TransformComponent& transform, MeshRendererComponent& mesh)
                    {
                        if ((useSpatialCulling && !visibleEntities.contains(entity))
                            || !mesh.drawable || !mesh.drawable->IsReady())
                            return;

                        ObjectTransform objectTransform = ToObjectTransform(world, entity, transform);
                        if (camera.enabled)
                        {
                            objectTransform.useViewProjection = true;
                            objectTransform.viewProjection = camera.viewProjection;
                        }

                        mesh.drawable->SetTransform(objectTransform);
                        mesh.drawable->Draw();
                        ++drawCalls;
                    });
            }
            UWU_PROFILE_PLOT("Scene mesh draw calls per frame", drawCalls);
            return creationAttempted;
        }

        bool IsLoadingResources() const
        {
            return m_hasPendingResources || !m_drawableQueue.empty();
        }

        void Shutdown(World& world)
        {
            m_drawableQueue.clear();
            m_queuedDrawables.clear();
            m_spatialGrid.Clear();
            m_hasPendingResources = false;
            world.ForEach<MeshRendererComponent>(
                [](EntityId /*entity*/, MeshRendererComponent& mesh)
                {
                    if (mesh.drawable)
                    {
                        mesh.drawable->Shutdown();
                        mesh.drawable.reset();
                    }
                    mesh.InvalidateDrawable();
                });
        }

    private:
        bool PumpDrawableQueue(World& world, IRenderer& renderer)
        {
            UWU_PROFILE_ZONE("GPU resource pump");
            constexpr auto timeBudget = std::chrono::milliseconds(2);
            const auto start = std::chrono::steady_clock::now();
            int64_t started = 0;
            while (!m_drawableQueue.empty() && started < 1
                && std::chrono::steady_clock::now() - start < timeBudget)
            {
                const EntityId entity = m_drawableQueue.front();
                m_drawableQueue.pop_front();
                m_queuedDrawables.erase(entity);

                auto* mesh = world.GetComponent<MeshRendererComponent>(entity);
                if (!mesh || !world.HasComponent<TransformComponent>(entity)
                    || !mesh->drawableDirty || mesh->initFailedLogged
                    || !RenderResourceBinder::CanFinalize(*mesh))
                    continue;

                FinalizeDrawable(world, entity, *mesh, renderer);
                ++started;
            }
            UWU_PROFILE_PLOT("GPU drawables queued", static_cast<int64_t>(m_drawableQueue.size()));
            UWU_PROFILE_PLOT("Scene drawable attempts per frame", started);
            return started != 0;
        }

        void FinalizeDrawable(World& world, EntityId entity, MeshRendererComponent& mesh, IRenderer& renderer)
        {
            UWU_PROFILE_ZONE("GPU resource finalize");
            const DrawableDesc desc{ mesh.mesh, mesh.material };
            auto drawable = renderer.CreateDrawable(desc);
            const TagComponent* tag = world.GetComponent<TagComponent>(entity);
            if (!drawable)
            {
                UWU_ENGINE_ERROR("[RenderSystem] Failed to create drawable for entity {} ({})",
                    entity, tag ? tag->name : "untagged");
                mesh.initFailedLogged = true;
                return;
            }

            if (mesh.drawable)
                mesh.drawable->Shutdown();
            mesh.drawable = std::move(drawable);
            mesh.drawableDirty = false;
            UWU_ENGINE_INFO("[RenderSystem] Drawable created for entity {} ({})",
                entity, tag ? tag->name : "untagged");
        }

        ObjectTransform ToObjectTransform(World& world, EntityId entity, const TransformComponent& transform) const
        {
            const TransformComponent worldTransform = BuildWorldTransform(world, entity, transform);

            ObjectTransform local;
            local.x = worldTransform.x;
            local.y = worldTransform.y;
            local.z = worldTransform.z;
            local.rotation = 0.0f;
            local.rotationX = worldTransform.rotationX;
            local.rotationY = worldTransform.rotationY;
            local.rotationZ = worldTransform.rotationZ;
            local.scale = 1.0f;
            local.scaleX = worldTransform.scaleX;
            local.scaleY = worldTransform.scaleY;
            local.scaleZ = worldTransform.scaleZ;

            return local;
        }

        CameraViewData FindActiveCamera(World& world, IRenderer* renderer) const
        {
            return BuildCameraView(world, renderer);
        }

        SpatialBounds2D ComputeBounds(const MeshData& mesh, const ObjectTransform& transform) const
        {
            float minX = -0.5f;
            float minY = -0.5f;
            float maxX = 0.5f;
            float maxY = 0.5f;

            if (!mesh.vertices.empty())
            {
                minX = maxX = mesh.vertices[0].position[0];
                minY = maxY = mesh.vertices[0].position[1];

                for (const auto& vertex : mesh.vertices)
                {
                    minX = (std::min)(minX, vertex.position[0]);
                    minY = (std::min)(minY, vertex.position[1]);
                    maxX = (std::max)(maxX, vertex.position[0]);
                    maxY = (std::max)(maxY, vertex.position[1]);
                }
            }

            const float rotationZ = transform.rotation + transform.rotationZ;
            const float c = std::cos(rotationZ);
            const float s = std::sin(rotationZ);
            const float corners[4][2] = {
                { minX, minY },
                { minX, maxY },
                { maxX, minY },
                { maxX, maxY }
            };

            SpatialBounds2D bounds;
            bool first = true;
            for (const auto& corner : corners)
            {
                const float scaledX = corner[0] * transform.scale * transform.scaleX;
                const float scaledY = corner[1] * transform.scale * transform.scaleY;
                const float worldX = transform.x + scaledX * c - scaledY * s;
                const float worldY = transform.y + scaledX * s + scaledY * c;

                if (first)
                {
                    bounds.minX = bounds.maxX = worldX;
                    bounds.minY = bounds.maxY = worldY;
                    first = false;
                }
                else
                {
                    bounds.minX = (std::min)(bounds.minX, worldX);
                    bounds.minY = (std::min)(bounds.minY, worldY);
                    bounds.maxX = (std::max)(bounds.maxX, worldX);
                    bounds.maxY = (std::max)(bounds.maxY, worldY);
                }
            }

            return bounds;
        }

        RenderResourceBinder m_resourceBinder;
        SpatialGrid m_spatialGrid{ 1.0f };
        std::deque<EntityId> m_drawableQueue;
        std::unordered_set<EntityId> m_queuedDrawables;
        bool m_hasPendingResources = false;
        bool m_spatialCullingEnabled = true;
    };
}
