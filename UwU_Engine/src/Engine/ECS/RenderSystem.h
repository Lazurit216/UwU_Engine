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

namespace UwU_Engine
{
    class UWU_API RenderSystem final : public ISystem
    {
    public:
        void Update(World& /*world*/, float /*dt*/) override {}

        bool IsSpatialCullingEnabled() const { return m_spatialCullingEnabled; }
        void SetSpatialCullingEnabled(bool enabled) { m_spatialCullingEnabled = enabled; }

        bool parallelMaterials = true;

        bool Render(World& world, IRenderer* renderer, JobSystem* jobs = nullptr)
        {
            if (!renderer || !renderer->IsReady())
                return false;

            UWU_PROFILE_ZONE("Scene mesh render");
            const CameraViewData camera = FindActiveCamera(world, renderer);
            renderer->SetSceneLighting(BuildSceneLighting(world, camera));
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

            int64_t created = 0;
            {
                UWU_PROFILE_ZONE("Scene resource binding");
                m_hasPendingResources = false;
                world.ForEach<TransformComponent, MeshRendererComponent>(
                    [this, &world, renderer, &created, useSpatialCulling, &visibleEntities](EntityId entity, TransformComponent&, MeshRendererComponent& mesh)
                    {
                        if (useSpatialCulling && !visibleEntities.contains(entity))
                            return;

                        const auto status = m_resourceBinder.Update(entity, mesh);
                        m_hasPendingResources |= status == RenderResourceBinder::Status::Pending;
                        if (status == RenderResourceBinder::Status::Ready && mesh.drawableDirty && !mesh.initFailedLogged
                            && FinalizeDrawable(world, entity, mesh, *renderer))
                            ++created;
                        if (!mesh.drawable && !mesh.mesh.vertices.empty()
                            && (status == RenderResourceBinder::Status::Unavailable || mesh.initFailedLogged))
                        {
                            MaterialDesc diagnostic;
                            diagnostic.shaderSourceCode =
                                "cbuffer X:register(b0){row_major float4x4 vp;} "
                                "float4 VS(float3 p:POSITION):SV_POSITION{return mul(float4(p,1),vp);} "
                                "float4 PS():SV_Target{return float4(1,0,1,1);}";
                            mesh.drawable = renderer->CreateDrawable({mesh.mesh, diagnostic});
                            mesh.diagnosticDrawable = true;
                        }
                    });
            }

            // Publish the first scene frame once all visible dependencies have settled.
            if (m_waitingForFirstFrame && m_hasPendingResources)
                return false;
            m_waitingForFirstFrame = false;

            m_packets.clear();
            world.ForEach<TransformComponent, MeshRendererComponent>(
                [&](EntityId entity, TransformComponent& transform, MeshRendererComponent& mesh)
                {
                    if ((useSpatialCulling && !visibleEntities.contains(entity)) || !mesh.drawable || !mesh.drawable->IsReady())
                        return;
                    auto t = ToObjectTransform(world, entity, transform);
                    t.useViewProjection = camera.enabled;
                    if (camera.enabled) t.viewProjection = camera.viewProjection;
                    // Components and drawable versions stay pinned until this frame's owner-thread wait.
                    m_packets.push_back({mesh.drawable.get(), &mesh.material, t, {},
                        mesh.drawableDirty || mesh.diagnosticDrawable || mesh.materialLoadFailedLogged
                        || mesh.textureLoadFailedLogged || mesh.shaderLoadFailedLogged});
                });
            auto prepare = [this](uint32_t begin, uint32_t end)
            {
                UWU_PROFILE_ZONE("Prepare material draw packets");
                for (auto i = begin; i < end; ++i)
                {
                    auto& p = m_packets[i];
                    if (!p.usePrevious) p.constants = p.drawable->PrepareMaterial(*p.material);
                }
            };
            const auto count = static_cast<uint32_t>(m_packets.size());
            UWU_PROFILE_PLOT("Parallel material preparation", static_cast<int64_t>(parallelMaterials && jobs && count >= 4));
            if (parallelMaterials && jobs && count >= 4)
                jobs->Wait(jobs->Dispatch(count, (std::min)(32u, (std::max)(1u, count / 4)), prepare, JobPriority::Frame));
            else
                prepare(0, count);
            {
                UWU_PROFILE_ZONE("Scene draw commands");
                for (const auto& p : m_packets)
                {
                    p.drawable->SetTransform(p.transform);
                    if (p.usePrevious) p.drawable->Draw();
                    else p.drawable->DrawPrepared(p.constants);
                }
            }
            const int64_t drawCalls = count;
            UWU_PROFILE_PLOT("Scene mesh draw calls per frame", drawCalls);
            if (created)
                UWU_ENGINE_INFO("[RenderSystem] Prepared {} drawables, submitted {} mesh draws this frame", created, drawCalls);
            return true;
        }

        bool IsLoadingResources() const
        {
            return m_hasPendingResources;
        }

        void Shutdown(World& world)
        {
            m_waitingForFirstFrame = true;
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
        bool FinalizeDrawable(World& world, EntityId entity, MeshRendererComponent& mesh, IRenderer& renderer)
        {
            UWU_PROFILE_ZONE("GPU resource finalize");
            const DrawableDesc desc{ mesh.mesh, mesh.material };
            auto drawable = renderer.CreateDrawable(desc);
            if (!drawable)
            {
                const auto* tag = world.GetComponent<TagComponent>(entity);
                UWU_ENGINE_ERROR("[RenderSystem] Failed to create drawable for entity {} ({})",
                    entity, tag ? tag->name : "untagged");
                mesh.initFailedLogged = true;
                return false;
            }

            if (mesh.drawable)
                mesh.drawable->Shutdown();
            mesh.drawable = std::move(drawable);
            mesh.diagnosticDrawable = false;
            mesh.drawableDirty = false;
            return true;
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

        struct DrawPacket
        {
            IDrawable* drawable;
            const MaterialDesc* material;
            ObjectTransform transform;
            MaterialConstants constants;
            bool usePrevious;
        };
        std::vector<DrawPacket> m_packets;
        RenderResourceBinder m_resourceBinder;
        SpatialGrid m_spatialGrid{ 1.0f };
        bool m_waitingForFirstFrame = true;
        bool m_hasPendingResources = false;
        bool m_spatialCullingEnabled = true;
    };
}
