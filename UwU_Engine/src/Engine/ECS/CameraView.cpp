#include "uwupch.h"
#include "CameraView.h"
#include "Engine/ECS/TransformHierarchy.h"

namespace UwU_Engine
{
    namespace
    {
        void CopyMatrixToRowMajorArray(const Matrix4& matrix, std::array<float, 16>& out)
        {
            for (int row = 0; row < 4; ++row)
            {
                for (int column = 0; column < 4; ++column)
                    out[row * 4 + column] = matrix[column][row];
            }
        }
    }

    Matrix4 BuildCameraViewMatrix(const TransformComponent& transform)
    {
        const Vector3 eye = transform.position;
        const Matrix4 rotation = RotationMatrix(transform.rotation);
        const Vector3 forward = Normalize(TransformDirection(rotation, Vector3{ 0.0f, 0.0f, 1.0f }));
        const Vector3 up = Normalize(TransformDirection(rotation, Vector3{ 0.0f, 1.0f, 0.0f }));
        return glm::lookAtLH(eye, eye + forward, up);
    }

    SceneLighting BuildSceneLighting(World& world, const CameraViewData& camera)
    {
        SceneLighting result;
        if (camera.enabled)
        {
            const auto& t = camera.transform;
            if (camera.camera.orthographic)
            {
                const Vector3 towardCamera = -Normalize(TransformDirection(RotationMatrix(t.rotation), Vector3{ 0, 0, 1 }));
                result.view = { towardCamera.x, towardCamera.y, towardCamera.z, 0 };
            }
            else
                result.view = { t.x, t.y, t.z, 1 };
        }

        // World uses unordered storage. Keep the lowest entity IDs if the buffer fills.
        std::array<EntityId, SceneLighting::MaxLights> ids{};
        world.ForEach<DirectionalLightComponent>([&](EntityId id, const DirectionalLightComponent& light)
        {
            const auto end = ids.begin() + result.count;
            const auto pos = std::lower_bound(ids.begin(), end, id);
            if (pos == ids.end()) return;
            const auto index = pos - ids.begin();
            if (result.count < SceneLighting::MaxLights) ++result.count;
            std::move_backward(pos, ids.begin() + result.count - 1, ids.begin() + result.count);
            auto& lights = result.lights;
            std::move_backward(lights.begin() + index, lights.begin() + result.count - 1, lights.begin() + result.count);
            *pos = id;
            const Vector3 direction = Normalize(-light.direction, Vector3{0.0f});
            const Vector3 energy = light.color * (std::max)(0.0f, light.intensity);
            lights[index].toLight = { direction.x, direction.y, direction.z, 0 };
            lights[index].radiance = { energy.x, energy.y, energy.z, 0 };
        });
        return result;
    }

    CameraViewData BuildCameraView(World& world, IRenderer* renderer)
    {
        CameraViewData view;
        const float width = renderer ? static_cast<float>(renderer->GetWidth()) : 1.0f;
        const float height = renderer ? static_cast<float>(renderer->GetHeight()) : 1.0f;
        const float aspect = height > 0.0f ? width / height : 1.0f;

        world.ForEach<CameraComponent, TransformComponent>(
            [&world, &view, aspect](EntityId entity, CameraComponent& camera, TransformComponent& local)
            {
                if (view.enabled || !camera.primary)
                    return;

                view.enabled = true;
                view.transform = BuildWorldTransform(world, entity, local);
                const auto& transform = view.transform;
                view.camera = camera;

                const float zoom = (std::max)(camera.zoom, 0.01f);
                const float designHalfWidth = (std::max)(camera.viewHalfWidth, 0.01f);
                const float designHalfHeight = (std::max)(camera.viewHalfHeight, 0.01f);
                const float designAspect = designHalfWidth / designHalfHeight;

                float halfWidth = designHalfWidth;
                float halfHeight = designHalfHeight;
                if (aspect >= designAspect)
                    halfWidth = designHalfHeight * aspect;
                else
                    halfHeight = designHalfWidth / (std::max)(aspect, 0.01f);

                halfWidth /= zoom;
                halfHeight /= zoom;
                view.visibleBounds = SpatialBounds2D{
                    transform.x - halfWidth,
                    transform.y - halfHeight,
                    transform.x + halfWidth,
                    transform.y + halfHeight
                };

                const float nearPlane = (std::max)(camera.nearPlane, 0.001f);
                const float farPlane = (std::max)(camera.farPlane, nearPlane + 1.0f);
                view.viewMatrix = BuildCameraViewMatrix(transform);

                view.projectionMatrix = camera.orthographic
                    ? glm::orthoLH_ZO(-halfWidth, halfWidth, -halfHeight, halfHeight, nearPlane, farPlane)
                    : glm::perspectiveLH_ZO(camera.EffectiveFovY(), aspect, nearPlane, farPlane);

                CopyMatrixToRowMajorArray(glm::transpose(view.projectionMatrix * view.viewMatrix), view.viewProjection);
            });

        return view;
    }
}
