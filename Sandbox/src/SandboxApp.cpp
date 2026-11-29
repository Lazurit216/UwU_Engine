#include "uwupch.h"
#include "UwU.h"
#include "Engine/Config.h"
#include "Engine/Renderer/DirectX12/DX12Renderer.h"
#include "Engine/GameState/States/LoadingState.h"
#include "Engine/GameState/States/GameplayState.h"
#include "Engine/GameState/States/GamePauseState.h"
#include "Engine/GameState/States/EditorState.h"

using namespace UwU_Engine;

class Sandbox : public Application
{
public:
    Sandbox() = default;
    ~Sandbox() = default;

protected:
    bool OnInit() override
    {
        std::wstring shaderBase;
        std::string configBase;
        if (IsDebuggerPresent())
        {
            UWU_INFO("Debugger detected - using source-tree path");
            shaderBase = L"..\\..\\Sandbox\\src\\";
            configBase = "..\\..\\Sandbox\\src\\";
        }
        const std::wstring shaderPath = shaderBase + L"Assets\\Shaders\\Color.hlsl";
        const std::string configPath= configBase+ "engine_config.json";
        m_cfg.Load(configPath);
        const std::string scenePath = configBase + m_cfg.GetString("sandbox.scene", "Assets\\Scenes\\test_cubes_40_static.json");

        Window* win0 = m_windowManager.Create(
            { m_cfg.GetInt("windows.primary.width",  1280),
              m_cfg.GetInt("windows.primary.height", 720),
              m_cfg.GetString("windows.primary.title", "UwU Engine - Primary") });
        if (!win0) return false;

        auto r0 = std::make_unique<DX12Renderer>();
        RendererConfig rendererConfig;
        rendererConfig.vsync = m_cfg.GetBool("engine.vsync", rendererConfig.vsync);
        if (!r0->Init(win0->GetNativeHandle(), win0->GetWidth(), win0->GetHeight(), rendererConfig))
            return false;

        auto bg0 = m_cfg.GetColor3("windows.primary.bgColor", { 0.0f, 0.0f, 0.0f });
        r0->SetClearColor(bg0[0], bg0[1], bg0[2]);

        WindowContext c0;
        c0.window = win0;
        c0.renderer = std::move(r0);
        RegisterContext(std::move(c0));

        // State chain (state manager runs against primary renderer)
        auto makePause = []() { return std::make_shared<GamePauseState>(); };
        const bool spatialCulling = m_cfg.GetBool("engine.spatialCulling", true);
        const bool parallelPhysics = m_cfg.GetBool("sandbox.parallelPhysics", true);
        auto makeGameplay = [makePause, shaderPath, scenePath, spatialCulling, parallelPhysics]()
            {
                auto gameplay = std::make_shared<GameplayState>(makePause, shaderPath, scenePath);
                gameplay->SetParallelPhysicsEnabled(parallelPhysics);
                gameplay->SetSpatialCullingEnabled(spatialCulling);
                return gameplay;
            };
        const bool startInPlay = m_cfg.GetBool("sandbox.startInPlay", false);
        auto makeEditor = [makeGameplay, scenePath, startInPlay]() -> std::shared_ptr<IGameState>
            {
                return std::make_shared<EditorState>(makeGameplay(), scenePath, startInPlay);
            };

        LoadingState::ScenePreloadDesc preloadDesc;
        preloadDesc.scenePath = scenePath;
        preloadDesc.fallbackShaderPath = shaderPath;
        InitStateManager(std::make_shared<LoadingState>(makeEditor, std::move(preloadDesc), 0.2f));

        UWU_ENGINE_INFO("[Sandbox] OnInit complete - 1 window");

        return true;
    }

private:
    Config m_cfg;
};

UwU_Engine::Application* UwU_Engine::CreateApplication()
{
    return new Sandbox();
}
