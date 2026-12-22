#pragma once

#include "Engine/ECS/Entity.h"
#include "Engine/ECS/System.h"

namespace UwU_Engine
{
    class InputManager;

    struct CameraNavigation
    {
        float orbitSpeed = 0.006f;
        float panSpeed = 0.005f;
        float zoomSpeed = 0.12f;
    };

    class UWU_API CameraControlSystem final : public ISystem
    {
    public:
        void Update(World& world, float dt) override;
        void Update(World& world, InputManager* input, bool dragging);
        CameraNavigation navigation;

        EntityId FindPrimaryCamera(World& world) const;
    };
}
