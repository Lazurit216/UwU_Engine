#include "uwupch.h"
#include "Application.h"
#include "Profiling.h"
#include "Engine/Editor/ImGuiLayer.h"
#include "Engine/Resources/ResourceManager.h"
#include "Renderer/DirectX12/DX12Renderer.h" 

namespace UwU_Engine 
{
	Application::Application() = default;

	Application::~Application()
	{
		ResourceManager::Instance().StopAsyncLoads(m_jobSystem);
	}

	void Application::Run()
	{
		UWU_ENGINE_INFO("Application is running...");
		m_jobSystem.Initialize();
		auto& resources = ResourceManager::Instance();
		resources.StartAsyncLoads(m_jobSystem);
		UWU_ENGINE_INFO("[Jobs] Started {} worker threads", m_jobSystem.WorkerCount());
		if (!OnInit())
		{
			resources.StopAsyncLoads(m_jobSystem);
			m_jobSystem.Shutdown();
			UWU_ENGINE_ERROR("OnInit() failed - aborting");
			return;
		}

		if (m_contexts.empty())
		{
			resources.StopAsyncLoads(m_jobSystem);
			m_jobSystem.Shutdown();
			UWU_ENGINE_ERROR("No WindowContexts registered - aborting");
			return;
		}

		InitImGuiLayer();
		UWU_ENGINE_INFO("Application is running ({} window(s))", m_contexts.size());
		m_timer.Reset();

		using Clock = std::chrono::steady_clock;
		std::unique_ptr<void, decltype(&CloseHandle)> frameTimer(
			CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
				TIMER_MODIFY_STATE | SYNCHRONIZE), &CloseHandle);
		auto deadline = Clock::now();
		while (m_isRunning)
		{
			UWU_PROFILE_ZONE("Frame");
			const auto frameStart = Clock::now();
			{
				UWU_PROFILE_ZONE("Input");
				for (auto& ctx : m_contexts)
					ctx.input.BeginFrame();
				m_windowManager.PollAll();
			}

			if (!m_isRunning)
				break;

			resources.PumpAsyncLoads();

			// Variable timestep
			m_timer.Tick();
			const float dt = m_timer.DeltaTime();

			{
				UWU_PROFILE_ZONE("FixedUpdate");
#ifdef TRACY_ENABLE
				int64_t fixedSteps = 0;
#endif
				m_fixedAccumulator += dt;
				while (m_fixedAccumulator >= m_fixedStep)
				{
					OnFixedUpdate(m_fixedStep);
					if (!m_contexts.empty() && m_contexts[0].active)
					{
						StateContext sCtx{ m_contexts[0].renderer.get(), &m_contexts[0].input, &m_jobSystem };
						m_stateManager.FixedUpdate(sCtx, m_fixedStep);
					}
					m_fixedAccumulator -= m_fixedStep;
#ifdef TRACY_ENABLE
					++fixedSteps;
#endif
				}
				UWU_PROFILE_PLOT("Fixed steps per frame", fixedSteps);
			}

			{
				UWU_PROFILE_ZONE("Update");
				OnUpdate(dt);

				if (!m_contexts.empty() && m_contexts[0].active)
				{
					StateContext sCtx{ m_contexts[0].renderer.get(), &m_contexts[0].input, &m_jobSystem };
					if (!m_stateManager.Update(sCtx, dt))
					{
						m_isRunning = false;
						break;
					}
				}
			}

			{
				UWU_PROFILE_ZONE("Render");
				for (int i = 0; i < static_cast<int>(m_contexts.size()); ++i)
					TickContext(m_contexts[i], i);
			}

			m_jobSystem.CollectCompleted();
			ShowStats();
			if (const unsigned limit = m_stateManager.FrameRateLimit())
			{
				UWU_PROFILE_ZONE("Frame pacing");
				const auto period = std::chrono::nanoseconds(1'000'000'000 / limit);
				if (frameStart - deadline >= period)
					deadline = frameStart;
				deadline += period;
				const auto remaining = deadline - Clock::now();
				if (remaining > Clock::duration::zero())
				{
					LARGE_INTEGER due{};
					due.QuadPart = -(std::max)(1LL,
						std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count() / 100);
					if (frameTimer && SetWaitableTimer(frameTimer.get(), &due, 0, nullptr, nullptr, FALSE))
						WaitForSingleObject(frameTimer.get(), INFINITE);
					else
						std::this_thread::sleep_until(deadline);
				}
			}
			else
				deadline = Clock::now();
			UWU_PROFILE_FRAME();
		}

		m_stateManager.Shutdown();
		resources.StopAsyncLoads(m_jobSystem);
		m_jobSystem.Shutdown();
		UWU_ENGINE_INFO("[Jobs] Stopped");
		ShutdownImGuiLayer();
		OnShutdown();
		UWU_ENGINE_INFO("=== Application shut down ===");
	}

	void Application::RegisterContext(WindowContext&& ctx)
	{
		int idx = static_cast<int>(m_contexts.size());
		m_contexts.emplace_back(std::move(ctx));
		BindContextEvents(m_contexts.back(), idx);
		UWU_ENGINE_INFO("Context {} registered", idx);
	}

	void Application::InitStateManager(std::shared_ptr<IGameState> initialState)
	{
		if (m_contexts.empty())
		{
			UWU_ENGINE_ERROR("InitStateManager: no contexts registered yet");
			return;
		}
		StateContext ctx{ m_contexts[0].renderer.get(), &m_contexts[0].input, &m_jobSystem };
		m_stateManager.Init(std::move(initialState), ctx);
	}

	void Application::BindContextEvents(WindowContext& ctx, int idx)
	{
		ctx.window->SetEventCallback([this, idx](Event& e)
			{
				OnEvent(e, idx);
			});
	}

	void Application::TickContext(WindowContext& ctx, int idx)
	{
		if (!ctx.active || ctx.minimized)              return;
		if (!ctx.renderer || !ctx.renderer->IsReady()) return;

		auto* primary = idx == 0 ? dynamic_cast<DX12Renderer*>(ctx.renderer.get()) : nullptr;
		auto* window = ctx.window->GetNativeHandle();
		if (primary) primary->capture.Begin(primary->GetDevice(), window);
		ctx.renderer->BeginFrame();
		if (!ctx.renderer->IsReady())
		{
			if (primary) primary->capture.End(primary->GetDevice(), window);
			return;
		}

		DX12Renderer* imguiRenderer = nullptr;
		if (idx == 0 && m_imguiLayer && m_imguiLayer->IsReady())
		{
			imguiRenderer = primary;
			if (imguiRenderer)
			{
				UWU_PROFILE_ZONE("ImGui begin frame");
				m_imguiLayer->BeginFrame();
			}
		}

		// State system renders only on the primary context
		if (idx == 0)
		{
			UWU_PROFILE_ZONE("State render");
			StateContext sCtx{ ctx.renderer.get(), &ctx.input, &m_jobSystem, m_imguiLayer.get() };
			m_stateManager.Render(sCtx);
		}

		// Per-context custom geometry hook.
		OnContextRender(idx, ctx.renderer.get());

		if (imguiRenderer)
		{
			UWU_PROFILE_ZONE("ImGui draw data");
			m_imguiLayer->EndFrame(*imguiRenderer);
		}

		ctx.renderer->EndFrame();
		if (primary) primary->capture.End(primary->GetDevice(), window);
	}

	void Application::OnEvent(Event& e, int idx)
	{
		UWU_ENGINE_EVENT("Event [{}]: {}", idx, e.GetName());

		EventDispatcher d(e);
		d.Dispatch<WindowCloseEvent>(std::bind(&Application::OnWindowClose, this, std::placeholders::_1, idx), EventType::WindowClose);
		d.Dispatch<WindowMinimizeEvent>(std::bind(&Application::OnWindowMinimize, this, std::placeholders::_1, idx), EventType::WindowMinimize);
		d.Dispatch<WindowMaximizeEvent>(std::bind(&Application::OnWindowMaximize, this, std::placeholders::_1, idx), EventType::WindowMaximize);
		d.Dispatch<WindowRestoreEvent>(std::bind(&Application::OnWindowRestore, this, std::placeholders::_1, idx), EventType::WindowRestore);
		d.Dispatch<WindowResizeEvent>(std::bind(&Application::OnWindowResize, this, std::placeholders::_1, idx), EventType::WindowResize);

		// Let the editor route each wheel event before it contributes to camera zoom.
		const bool wheel = e.GetType() == EventType::MouseWheel;
		if (!wheel)
			m_contexts[idx].input.OnEvent(e);

		if (!e.Handled && idx == 0 && !m_contexts.empty())
		{
			StateContext sCtx{ m_contexts[0].renderer.get(), &m_contexts[0].input, &m_jobSystem };
			m_stateManager.OnEvent(sCtx, e);
		}

		if (wheel && !e.Handled)
			m_contexts[idx].input.OnEvent(e);
	}

	void Application::OnWindowClose(WindowCloseEvent& e, int idx)
	{
		UWU_ENGINE_INFO("[App] Window {} closed", idx);
		m_contexts[idx].active = false;

		if (idx == 0)
		{
			m_isRunning = false;
			UWU_ENGINE_INFO("[App] Primary window closed - shutting down");
		}
	}

	void Application::OnWindowMinimize(WindowMinimizeEvent& e, int idx)
	{
		m_contexts[idx].minimized = true;
		UWU_ENGINE_INFO("[App] Window {} minimized", idx);
	}

	void Application::OnWindowMaximize(WindowMaximizeEvent& e, int idx)
	{
		m_contexts[idx].minimized = false;
	}

	void Application::OnWindowRestore(WindowRestoreEvent& e, int idx)
	{
		m_contexts[idx].minimized = false;
	}

	void Application::OnWindowResize(WindowResizeEvent& e, int idx)
	{
		UWU_ENGINE_INFO("[App] Window {} resized - {}x{}", idx, e.GetWidth(), e.GetHeight());
		if (m_contexts[idx].renderer)
			m_contexts[idx].renderer->OnResize(e.GetWidth(), e.GetHeight());
	}

	void Application::InitImGuiLayer()
	{
		if (m_contexts.empty() || !m_contexts[0].window || !m_contexts[0].renderer)
			return;

		auto* dx12Renderer = dynamic_cast<DX12Renderer*>(m_contexts[0].renderer.get());
		if (!dx12Renderer)
		{
			UWU_ENGINE_WARN("[ImGui] Skipped: primary renderer is not DX12");
			return;
		}

		m_imguiLayer = std::make_unique<ImGuiLayer>();
		if (!m_imguiLayer->Init(m_contexts[0].window->GetNativeHandle(), *dx12Renderer, m_editorThemesDirectory))
		{
			UWU_ENGINE_WARN("[ImGui] Layer disabled after init failure");
			m_imguiLayer.reset();
		}
	}

	void Application::ShutdownImGuiLayer()
	{
		if (m_imguiLayer)
		{
			m_imguiLayer->Shutdown();
			m_imguiLayer.reset();
		}
	}

	void Application::ShowStats()
	{
		++m_statsFrames;
		m_statsSeconds += m_timer.DeltaTimeD();

		if (m_statsSeconds >= 1.0)
		{
			const double fps = m_statsFrames / m_statsSeconds;
			const double dtMs = 1000.0 / fps;

			std::string stats = " |  FPS: "
				+ std::to_string(std::lround(fps))
				+ "  dt: "
				+ std::to_string(dtMs).substr(0, 5) + "ms";

			for (auto& ctx : m_contexts)
				if (ctx.active && ctx.window)
					ctx.window->SetTitle(ctx.window->GetOriginalTitle() + stats);
			m_statsSeconds = 0.0;
			m_statsFrames = 0;
		}
	}
}
