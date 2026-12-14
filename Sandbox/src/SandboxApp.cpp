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
        namespace fs = std::filesystem;
        std::wstring executable(MAX_PATH, L'\0');
        for (;;)
        {
            const auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
            if (length == 0)
            {
                UWU_ENGINE_ERROR("[Sandbox] GetModuleFileNameW failed (Win32 error {})", GetLastError());
                return false;
            }
            if (length < executable.size())
            {
                executable.resize(length);
                break;
            }
            executable.resize(executable.size() * 2);
        }
        // Visual Studio starts in Sandbox/src. Packaged runs use the files beside Sandbox.exe.
        fs::path base = fs::path(executable).parent_path();
        if (IsDebuggerPresent() && fs::is_regular_file("engine_config.json"))
            base = fs::current_path();
        const auto shaderPath = (base / "Assets/Shaders/Color.hlsl").wstring();
        m_cfg.Load((base / "engine_config.json").string());
        const auto scenePath = (base / m_cfg.GetString("sandbox.scene", "Assets\\Scenes\\test_cubes_40_static.json")).string();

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
        c0.input.BindAction("PlayerMoveLeft", { VK_LEFT });
        c0.input.BindAction("PlayerMoveRight", { VK_RIGHT });
        c0.input.BindAction("PlayerMoveForward", { VK_UP });
        c0.input.BindAction("PlayerMoveBackward", { VK_DOWN });
        c0.input.BindAction("PlayerJump", { VK_SPACE });
        c0.input.BindAction("Pulse", { VK_SPACE });
        c0.input.BindAction("PushSphere", { 'F' });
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
