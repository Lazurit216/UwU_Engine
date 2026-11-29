#pragma once

#include "Engine/ECS/CameraView.h"
#include "Engine/Physics/PhysicsSystem.h"
#include "Engine/Renderer/IRenderer.h"
#include "Engine/Resources/Resource.h"
#include "Engine/Resources/ResourceTypes.h"

namespace UwU_Engine
{
    class PhysicsDebugRenderSystem
    {
    public:
        void SetVisible(bool visible) { m_visible = visible; }
        bool IsVisible() const { return m_visible; }
        void ToggleVisible() { m_visible = !m_visible; }

        void SetShaderPath(std::wstring shaderPath);
        void Render(World& world, IRenderer* renderer);
        void Shutdown();

    private:
        std::unique_ptr<IDrawable> CreateShape(IRenderer& renderer, const ColliderComponent& collider) const;

        ObjectTransform BuildTransform(
            const TransformComponent& transform,
            const ColliderComponent& collider,
            const CameraViewData& camera) const;

        std::wstring m_shaderPath = L"Assets\\Shaders\\Color.hlsl";
        std::shared_ptr<Resource<ShaderAsset>> m_shader;
        bool m_visible = true;
        // Box/sphere, each in solid-collider and trigger colors.
        std::array<std::array<std::unique_ptr<IDrawable>, 2>, 2> m_shapes;
    };
}
