#pragma once
// Adapter interface for all rendering backends.
//
// Lifecycle contract:
//   Init(hwnd, w, h)  -  one call at startup
//   BeginFrame()      -  start of each frame (transition resources, clear)
//   EndFrame()        -  end of each frame (present, flip)
//   OnResize(w, h)    -  whenever the window changes size
//   Shutdown()        -  release all GPU resources (call before destructor)

#include "Engine/Core.h"
#include "Engine/Renderer/IDrawable.h"
namespace UwU_Engine
{

    // Matches the b2 constant buffer in Lighting.hlsli.
    struct SceneLighting
    {
        static constexpr uint32_t MaxLights = 8;
        struct Light
        {
            std::array<float, 4> toLight{};
            std::array<float, 4> radiance{};
        };
        // Orthographic: direction towards camera (w=0). Perspective: eye position (w=1).
        std::array<float, 4> view{ 0, 0, -1, 0 };
        uint32_t count = 0;
        uint32_t padding[3]{};
        std::array<Light, MaxLights> lights{};
    };
    static_assert(sizeof(SceneLighting) == 32 + 32 * SceneLighting::MaxLights);

    struct RendererConfig
    {
        uint32_t    backBufferCount = 2;  
        bool        vsync = true;
        bool        debugLayer = true; // enable DX12 debug layer in Debug builds
        std::string windowTitle = "Renderer";
    };

    class UWU_API IRenderer
    {
    public:
        virtual ~IRenderer() = default;

        //Lifecycle

        virtual bool Init(void* windowHandle, uint32_t width, uint32_t height,
            const RendererConfig& cfg = {}) = 0;

        static std::unique_ptr<IRenderer> Create();

        virtual void Shutdown() = 0;
        virtual void OnResize(uint32_t width, uint32_t height) = 0;

        //Per-frame
        virtual void BeginFrame() = 0;
        virtual void SetSceneLighting(const SceneLighting& lighting) = 0;
        virtual void EndFrame() = 0;

        //Utility
        virtual uint32_t GetWidth()  const = 0;
        virtual uint32_t GetHeight() const = 0;
        virtual bool     IsReady()   const = 0;

        virtual bool IsVSyncEnabled() const = 0;
        virtual void SetVSyncEnabled(bool enabled) = 0;

        // Clear colour that states can set (e.g. menus use a different colour).
        virtual void SetClearColor(float r, float g, float b, float a = 1.0f) = 0;

        // Renderer-backed drawable factories used by engine systems.
        virtual std::unique_ptr<IDrawable> CreateDrawable(const DrawableDesc& desc) = 0;
    };

}
