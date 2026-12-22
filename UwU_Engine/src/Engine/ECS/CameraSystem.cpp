#include "uwupch.h"
#include "CameraSystem.h"

#include "Engine/ECS/Components.h"
#include "Engine/Input/InputManager.h"

namespace UwU_Engine
{
    namespace
    {
        Vector3 TransformDirection(const TransformComponent& transform, const Vector3& direction)
        {
            const Matrix4 rotation = RotationMatrix(
                transform.rotationX,
                transform.rotationY,
                transform.rotationZ);
            return Normalize(UwU_Engine::TransformDirection(rotation, direction));
        }
    }

    void CameraControlSystem::Update(World& world, float)
    {
        Update(world, nullptr, false);
    }

    void CameraControlSystem::Update(World& world, InputManager* input, bool dragging)
    {
        if (!input || (!dragging && input->GetMouseWheelDelta() == 0.0f))
            return;

        EntityId cameraEntity = FindPrimaryCamera(world);
        if (cameraEntity == kInvalidEntity)
            return;

        auto* transform = world.GetComponent<TransformComponent>(cameraEntity);
        auto* camera = world.GetComponent<CameraComponent>(cameraEntity);
        if (!transform || !camera)
            return;

        const float wheelDelta = input->GetMouseWheelDelta();
        if (wheelDelta != 0.0f)
            camera->zoom = std::clamp(camera->zoom * std::exp(wheelDelta * navigation.zoomSpeed), 0.05f, 20.0f);

        if (!dragging || !input->IsMouseDown(MouseButton::Middle)) return;
        const float dx = input->GetMouseDeltaX();
        const float dy = input->GetMouseDeltaY();
        if (dx == 0 && dy == 0) return;

        Vector3 offset;
        if (input->IsKeyDown(VK_SHIFT))
        {
            const auto right = TransformDirection(*transform, { 1, 0, 0 });
            const auto up = TransformDirection(*transform, { 0, 1, 0 });
            offset = (up * dy - right * dx) * (navigation.panSpeed / (std::max)(camera->zoom, 0.05f));
        }
        else
        {
            // Hold the point on the optical axis fixed while rotating around it.
            constexpr float orbitRadius = 6.0f;
            const auto before = TransformDirection(*transform, { 0, 0, 1 });
            transform->rotationY += dx * navigation.orbitSpeed;
            transform->rotationX = std::clamp(transform->rotationX + dy * navigation.orbitSpeed, -1.55f, 1.55f);
            offset = (before - TransformDirection(*transform, { 0, 0, 1 })) * orbitRadius;
        }
        transform->x += offset.x;
        transform->y += offset.y;
        transform->z += offset.z;
    }

    EntityId CameraControlSystem::FindPrimaryCamera(World& world) const
    {
        EntityId result = kInvalidEntity;
        world.ForEach<CameraComponent, TransformComponent>(
            [&result](EntityId entity, CameraComponent& camera, TransformComponent& /*transform*/)
            {
                if (result == kInvalidEntity && camera.primary)
                    result = entity;
            });
        return result;
    }
}
