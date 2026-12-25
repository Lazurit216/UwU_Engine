#include "uwupch.h"
#include "EditorState.h"

#include "Engine/ECS/CameraView.h"
#include "Engine/ECS/RenderResourceBinder.h"
#include "Engine/ECS/TransformHierarchy.h"
#include "Engine/Editor/ImGuiLayer.h"
#include "Engine/Events/KeyboardEvents.h"
#include "Engine/Logger.h"
#include "Engine/CrashReporter.h"
#include "BuildInfo.h"
#include "Engine/Profiling.h"
#include "Engine/Renderer/MeshGeometry.h"
#include "Engine/Renderer/DirectX12/DX12Renderer.h"

#include <nlohmann/json.hpp>
#include "imgui.h"
#include "imgui_internal.h"
#include "ImGuizmo.h"

#if defined(_WIN32)
#include <shellapi.h>
#endif

namespace UwU_Engine
{
#ifdef UWU_CRASH_DEMO
    // Keep an actual idiv and a stable source line in optimized releases.
    __declspec(noinline) void DemoDivideByZero(int divisor)
    {
        volatile int result = 42 / divisor;
    }

    __declspec(noinline) void DemoAccessViolation(volatile int* address)
    {
        *address = 42;
    }

    __declspec(noinline) void DemoAssertionFailure(bool condition)
    {
        // Standard assert is compiled out with NDEBUG. Preserve exception context in Release.
        constexpr DWORD assertionFailure = 0xC0000420; // STATUS_ASSERTION_FAILURE
        if (!condition)
            RaiseException(assertionFailure, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    }
#endif
    namespace
    {
        // Keep reset actions with the caption so the control gets the full row.
        bool InspectorFieldHeader(const char* caption, const char* resetAction = nullptr)
        {
            const float available = ImGui::GetContentRegionAvail().x;
            ImGui::TextWrapped("%s", caption);
            bool reset = false;
            if (resetAction)
            {
                const auto& style = ImGui::GetStyle();
                const float buttonWidth = ImGui::CalcTextSize(resetAction).x + 2.0f * style.FramePadding.x;
                if (ImGui::GetItemRectSize().x + style.ItemSpacing.x + buttonWidth <= available)
                    ImGui::SameLine();
                reset = ImGui::SmallButton(resetAction);
            }
            ImGui::SetNextItemWidth(-FLT_MIN);
            return reset;
        }

        std::string InspectorField(const char* caption)
        {
            InspectorFieldHeader(caption);
            return std::string("##") + caption;
        }

        bool BlueButton(const char* label, ImVec2 size)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{ 0.06f, 0.36f, 0.76f, 1.0f });
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{ 0.10f, 0.45f, 0.90f, 1.0f });
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{ 0.04f, 0.27f, 0.61f, 1.0f });
            const bool pressed = ImGui::Button(label, size);
            ImGui::PopStyleColor(3);
            return pressed;
        }

        bool IsMouseEvent(EventType type)
        {
            return type == EventType::MouseMoved
                || type == EventType::MouseButtonPressed
                || type == EventType::MouseButtonReleased;
        }

        bool IsKeyboardEvent(EventType type)
        {
            return type == EventType::KeyPressed || type == EventType::KeyReleased;
        }

        void DrawLightGizmos(World& world, EntityId selected, const Matrix4& viewProjection,
            ImVec2 renderPos, ImVec2 renderSize, ImVec2 scenePos, ImVec2 sceneSize)
        {
            auto* draw = ImGui::GetBackgroundDrawList();
            const ImRect bounds(scenePos, { scenePos.x + sceneSize.x, scenePos.y + sceneSize.y });
            draw->PushClipRect(bounds.Min, bounds.Max, true);
            world.ForEach<DirectionalLightComponent, TransformComponent>(
                [&](EntityId id, const DirectionalLightComponent& light, const TransformComponent& transform)
            {
                const auto position = BuildWorldTransformMatrix(world, id, transform)[3];
                const Vector4 p = viewProjection * position;
                if (p.w <= 0.0f || p.z < 0.0f || p.z > p.w) return;
                const ImVec2 center{
                    renderPos.x + (1.0f + p.x / p.w) * renderSize.x * 0.5f,
                    renderPos.y + (1.0f - p.y / p.w) * renderSize.y * 0.5f };
                if (!bounds.Contains(center)) return;

                constexpr ImU32 shadow = IM_COL32(24, 19, 14, 225);
                constexpr ImU32 gold = IM_COL32(255, 206, 82, 255);
                const auto point = [&](float x, float y) { return ImVec2{center.x + x, center.y + y}; };
                const auto line = [&](ImVec2 from, ImVec2 to, ImU32 color, float width) {
                    draw->AddLine(from, to, shadow, width + 2.5f);
                    draw->AddLine(from, to, color, width);
                };
                if (id == selected)
                    draw->AddCircle(center, 16.0f, IM_COL32(255, 246, 188, 255), 32, 2.0f);
                draw->AddCircleFilled(center, 7.5f, shadow);
                draw->AddCircleFilled(center, 6.0f, gold);
                for (int i = 0; i < 8; ++i)
                {
                    const float angle = i * 0.78539816f;
                    const float x = std::cos(angle), y = std::sin(angle);
                    line(point(x * 9, y * 9), point(x * 12, y * 12), gold, 2.0f);
                }

                if (LengthSquared(light.direction) <= 0.000001f) return;
                // Project the tangent after perspective division. The arrow stays readable at any zoom.
                const Vector4 d = viewProjection * Vector4{ Normalize(light.direction), 0.0f };
                const float dx = (d.x - p.x / p.w * d.w) * renderSize.x;
                const float dy = -(d.y - p.y / p.w * d.w) * renderSize.y;
                const float length = std::hypot(dx, dy);
                if (length < 0.001f)
                {
                    // Along the view axis: a dot points toward the viewer, a cross away.
                    if (d.z < 0) draw->AddCircleFilled(center, 2.5f, shadow);
                    else
                    {
                        draw->AddLine(point(-3,-3), point(3,3), shadow, 2);
                        draw->AddLine(point(-3,3), point(3,-3), shadow, 2);
                    }
                    return;
                }
                const float x = dx / length, y = dy / length;
                const auto ray = [&](float along, float side) {
                    return point(x * along - y * side, y * along + x * side);
                };
                const auto color = ImGui::ColorConvertFloat4ToU32(
                    { light.color.x, light.color.y, light.color.z, 1.0f });
                const float tip = id == selected ? 96.0f : 76.0f;
                line(ray(14, 0), ray(tip - 8, 0), color, id == selected ? 3.5f : 2.5f);
                draw->AddTriangleFilled(ray(tip + 2, 0), ray(tip - 13, 8), ray(tip - 13, -8), shadow);
                draw->AddTriangleFilled(ray(tip, 0), ray(tip - 11, 6), ray(tip - 11, -6), color);
            });
            draw->PopClipRect();
        }

        ImGuizmo::OPERATION ToGizmoOperation(int operation)
        {
            switch (operation)
            {
            case 1: return ImGuizmo::ROTATE;
            case 2: return ImGuizmo::SCALE;
            case 0:
            default:
                return ImGuizmo::TRANSLATE;
            }
        }

        std::string EntityDisplayName(const World& world, EntityId entity)
        {
            if (entity == kInvalidEntity)
                return "<none>";

            if (const auto* tag = world.GetComponent<TagComponent>(entity))
                return tag->name;

            return std::format("Entity {}", entity);
        }

        std::string ToAssetLabel(const std::filesystem::path& root, const std::filesystem::path& path)
        {
            std::error_code error;
            const std::filesystem::path relative = std::filesystem::relative(path, root, error);
            return (error ? path.filename() : relative).string();
        }

        bool HasExtension(const std::filesystem::path& path, std::initializer_list<const char*> extensions)
        {
            std::string extension = path.extension().string();
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

            for (const char* expected : extensions)
            {
                if (extension == expected)
                    return true;
            }

            return false;
        }

        bool IsMeshAssetPath(const std::filesystem::path& path)
        {
            return HasExtension(path, { ".obj", ".fbx", ".dae", ".gltf", ".glb", ".3ds", ".blend" });
        }

        bool IsMaterialAssetPath(const std::filesystem::path& path)
        {
            const std::string filename = path.filename().string();
            return HasExtension(path, { ".json" })
                && filename.find(".material") != std::string::npos;
        }

        bool IsJsonAssetIn(const std::filesystem::path& path, const char* folder)
        {
            if (!HasExtension(path, { ".json" }) || IsMaterialAssetPath(path))
                return false;
            auto parent = path.parent_path();
            while (parent.has_relative_path() && parent.parent_path().filename() != "Assets")
                parent = parent.parent_path();
            return parent.filename() == folder;
        }

        bool IsPrefabAssetPath(const std::filesystem::path& path)
        {
            return IsJsonAssetIn(path, "Prefabs");
        }

        bool IsSceneAssetPath(const std::filesystem::path& path)
        {
            return IsJsonAssetIn(path, "Scenes") && !path.filename().string().starts_with("__editor_");
        }

        const char* AssetTypeLabel(const std::filesystem::path& path)
        {
            if (IsMeshAssetPath(path)) return "Mesh";
            if (IsMaterialAssetPath(path)) return "Material";
            if (IsPrefabAssetPath(path)) return "Prefab";
            if (HasExtension(path, { ".lua" })) return "Lua";
            if (IsSceneAssetPath(path)) return "Scene";
            if (HasExtension(path, { ".png", ".jpg", ".jpeg", ".tga", ".bmp" })) return "Texture";
            if (HasExtension(path, { ".hlsl" })) return "Shader";
            if (HasExtension(path, { ".mtl" })) return "Model material";
            return "File";
        }

        ImVec4 AssetTypeColor(const std::filesystem::path& path)
        {
            if (IsMeshAssetPath(path)) return ImVec4{ 0.70f, 0.86f, 1.00f, 1.0f };
            if (IsMaterialAssetPath(path)) return ImVec4{ 1.00f, 0.78f, 0.42f, 1.0f };
            if (IsPrefabAssetPath(path)) return ImVec4{ 0.36f, 0.68f, 1.00f, 1.0f };
            if (HasExtension(path, { ".lua" })) return ImVec4{ 0.43f, 0.86f, 0.83f, 1.0f };
            if (IsSceneAssetPath(path)) return ImVec4{ 0.74f, 1.00f, 0.66f, 1.0f };
            if (HasExtension(path, { ".png", ".jpg", ".jpeg", ".tga", ".bmp" })) return ImVec4{ 0.95f, 0.72f, 1.00f, 1.0f };
            if (HasExtension(path, { ".hlsl" })) return ImVec4{ 0.60f, 0.82f, 1.00f, 1.0f };
            return ImVec4{ 0.84f, 0.86f, 0.90f, 1.0f };
        }

        void DrawAssetTile(const std::filesystem::path& path, bool folder, ImVec2 pos, float width)
        {
            auto* draw = ImGui::GetWindowDrawList();
            const float cx = pos.x + width * 0.5f;
            const float y = pos.y + 6.0f;
            const ImU32 color = folder ? IM_COL32(241, 192, 93, 255) : ImGui::GetColorU32(AssetTypeColor(path));
            if (folder)
            {
                draw->AddRectFilled({cx - 21, y + 4}, {cx - 2, y + 16}, IM_COL32(202, 143, 57, 255), 3);
                draw->AddRectFilled({cx - 21, y + 9}, {cx + 21, y + 35}, IM_COL32(202, 143, 57, 255), 3);
                draw->AddRectFilled({cx - 21, y + 13}, {cx + 21, y + 35}, color, 3);
            }
            else
            {
                draw->AddRectFilled({cx - 14, y}, {cx + 5, y + 36}, color, 2);
                draw->AddRectFilled({cx - 14, y + 9}, {cx + 14, y + 36}, color, 2);
                draw->AddTriangleFilled({cx + 6, y}, {cx + 14, y + 8}, {cx + 6, y + 8}, color);
                for (float line : {16.0f, 21.0f, 26.0f})
                    draw->AddRectFilled({cx - 9, y + line}, {cx + 8, y + line + 2}, IM_COL32(25, 30, 40, 135));
            }
            const auto name = path.filename().string();
            const auto size = ImGui::CalcTextSize(name.c_str());
            const float start = (std::max)(pos.x + 3, cx - size.x * 0.5f);
            const float end = pos.x + width - 3;
            ImGui::RenderTextEllipsis(draw, {start, y + 41}, {end, y + 41 + size.y}, end, name.c_str(), nullptr, &size);
            const char* type = folder ? "Folder" : AssetTypeLabel(path);
            draw->AddText({cx - ImGui::CalcTextSize(type).x * 0.5f, y + 43 + size.y}, color, type);
        }

    }

    EditorState::EditorState(std::shared_ptr<GameplayState> gameplayState, std::string scenePath, bool startInPlay)
        : m_gameplayState(std::move(gameplayState))
        , m_assetsRoot(GameplayState::ResolveAssetsRoot(scenePath))
        , m_startInPlay(startInPlay || CrashReporter::SmokeTest())
    {
    }

    void EditorState::OnEnter(const StateContext& ctx)
    {
        if (m_gameplayState)
        {
            m_gameplayState->OnEnter(ctx);
            SelectFirstEntity(m_gameplayState->GetWorld());
        }

        RefreshAssets();
        UWU_ENGINE_INFO("[Editor] Entered");
    }

    void EditorState::OnExit(const StateContext& ctx)
    {
        m_prefab.reset();
        m_playSnapshot = {};
        m_simulationEnabled = false;
        if (m_gameplayState)
            m_gameplayState->OnExit(ctx);
        UWU_ENGINE_INFO("[Editor] Exited");
    }

    void EditorState::OnPause(const StateContext& ctx)
    {
        if (m_gameplayState)
            m_gameplayState->OnPause(ctx);
    }

    void EditorState::OnResume(const StateContext& ctx)
    {
        if (m_gameplayState)
            m_gameplayState->OnResume(ctx);
    }

    bool EditorState::OnEvent(const StateContext& ctx, Event& e)
    {
        if (ImGui::GetCurrentContext())
        {
            const ImGuiIO& io = ImGui::GetIO();
            const bool middlePress = e.GetType() == EventType::MouseButtonPressed
                && static_cast<MouseButtonPressedEvent&>(e).GetButton() == MouseButton::Middle;
            if (e.GetType() == EventType::MouseButtonReleased
                && static_cast<MouseButtonReleasedEvent&>(e).GetButton() == MouseButton::Middle)
                m_cameraDrag = false;
            if (middlePress || e.GetType() == EventType::MouseWheel)
            {
                // Use the event coordinates, not last frame's hovered window.
                const auto origin = ImGui::GetMainViewport()->Pos;
                const auto position = [origin](const auto& event) {
                    return ImVec2{ origin.x + event.GetX(), origin.y + event.GetY() };
                };
                const auto pos = middlePress ? position(static_cast<const MouseButtonPressedEvent&>(e))
                                             : position(static_cast<const MouseWheelEvent&>(e));
                const auto* scene = ImGui::DockBuilderGetNode(m_sceneDockNodeId);
                ImGuiWindow* hovered = nullptr;
                ImGui::FindHoveredWindowEx(pos, true, &hovered, nullptr);
                e.Handled = !scene || !scene->Rect().Contains(pos) || hovered != nullptr
                    || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) || ImGuizmo::IsUsing();
                if (middlePress) m_cameraDrag = !e.Handled && !m_simulationEnabled;
                return e.Handled;
            }
            if (m_gameplayState && !io.WantTextInput && e.GetType() == EventType::KeyReleased
                && static_cast<KeyReleasedEvent&>(e).GetKeyCode() == VK_F8)
            {
                m_gameplayState->SetParallelMaterials(!m_gameplayState->ParallelMaterials());
                UWU_ENGINE_INFO("[Materials] Parallel preparation: {}", m_gameplayState->ParallelMaterials());
                e.Handled = true;
                return true;
            }
            if (m_gameplayState && !io.WantTextInput && e.GetType() == EventType::KeyPressed
                && static_cast<KeyPressedEvent&>(e).GetKeyCode() == VK_F9)
                return m_gameplayState->OnEvent(ctx, e);

            if ((IsMouseEvent(e.GetType()) && io.WantCaptureMouse)
                || (IsKeyboardEvent(e.GetType()) && io.WantCaptureKeyboard))
            {
                e.Handled = true;
                return true;
            }
        }

        if (!m_simulationEnabled && e.GetType() == EventType::KeyPressed
            && static_cast<KeyPressedEvent&>(e).GetKeyCode() == VK_ESCAPE)
            return false;
        return m_gameplayState ? m_gameplayState->OnEvent(ctx, e) : false;
    }

    void EditorState::FixedUpdate(const StateContext& ctx, float fixedDt)
    {
        if (m_simulationEnabled && m_gameplayState && !m_gameplayState->IsSceneLoading())
            m_gameplayState->FixedUpdate(ctx, fixedDt);
    }

    StateTransition EditorState::Update(const StateContext& ctx, float dt)
    {
        if (!m_gameplayState)
            return StateTransition::None();

        UpdateStatistics(dt);
        m_gameplayState->Audio().PumpCompletions();
        // Pending entity IDs belong to the current world. A loaded scene can reuse them.
        ApplyPendingEditorOperations(m_gameplayState->GetWorld());
        ApplyPendingSceneLoad();
        if (!m_gameplayState->IsSceneLoading())
            m_gameplayState->Scripts().PollReload(m_gameplayState->GetWorld(), ctx.jobs);
        if (m_startInPlay && !m_gameplayState->IsSceneLoading())
        {
            m_startInPlay = false;
            if (m_gameplayState->HasScene()) TogglePlayMode();
        }

        StateTransition transition = StateTransition::None();
        if (m_simulationEnabled && !m_gameplayState->IsSceneLoading())
        {
            transition = m_gameplayState->Update(ctx, dt);
            if (CrashReporter::SmokeTest() && m_gameplayState->HasScene())
            {
                UWU_ENGINE_INFO("SMOKE_PLAY {} {}", UWU_BUILD_ID, m_gameplayState->GetScenePath());
                return StateTransition::Pop();
            }
        }
        else if (m_simulationEnabled)
            m_gameplayState->Audio().Update(dt);
        else if (!m_gameplayState->IsSceneLoading() && !ImGuizmo::IsUsing())
            m_cameraSystem.Update(m_gameplayState->GetWorld(), ctx.input, m_cameraDrag);

        if (m_selectedEntity != kInvalidEntity && !m_gameplayState->GetWorld().IsAlive(m_selectedEntity))
            SelectFirstEntity(m_gameplayState->GetWorld());

        return transition;
    }

    void EditorState::Render(const StateContext& ctx)
    {
        if (m_gameplayState)
            m_gameplayState->Render(ctx);

        if (ImGui::GetCurrentContext())
            DrawEditorUi(ctx);
    }

    void EditorState::DrawEditorUi(const StateContext& ctx)
    {
        UWU_PROFILE_ZONE("Editor UI");
        DrawToolbar(ctx);
        DrawDockspace();

        if (!m_gameplayState)
            return;

        World& world = m_gameplayState->GetWorld();
        DrawSceneWindow(ctx, world);
        DrawHierarchy(world);
        DrawInspector(world);
        DrawAssets();
        DrawConsole();
        DrawStatistics(world);
        if (m_showAudio) DrawAudio(world);
    }

    void EditorState::DrawDockspace()
    {
        ImGuiViewport* viewport = ImGui::GetMainViewport();
        const ImGuiID dockspaceId = ImGui::GetID("UwUEditorDockspace");

        if (!m_dockLayoutBuilt)
        {
            m_dockLayoutBuilt = true;
            ImGui::DockBuilderRemoveNode(dockspaceId);
            ImGui::DockBuilderAddNode(dockspaceId,
                ImGuiDockNodeFlags_DockSpace | ImGuiDockNodeFlags_PassthruCentralNode);
            ImGui::DockBuilderSetNodePos(dockspaceId, viewport->WorkPos);
            ImGui::DockBuilderSetNodeSize(dockspaceId, viewport->WorkSize);

            ImGuiID leftId = 0;
            ImGuiID rightId = 0;
            ImGuiID bottomId = 0;
            ImGuiID centerId = dockspaceId;
            ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Left, 0.20f, &leftId, &centerId);
            ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Right, 0.25f, &rightId, &centerId);
            ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Down, 0.28f, &bottomId, &centerId);
            m_sceneDockNodeId = centerId;

            ImGui::DockBuilderDockWindow("Hierarchy", leftId);
            ImGui::DockBuilderDockWindow("Inspector", rightId);
            ImGui::DockBuilderDockWindow("Assets", bottomId);
            ImGui::DockBuilderDockWindow("Console", bottomId);
            ImGui::DockBuilderDockWindow("Statistics", bottomId);
            ImGui::DockBuilderFinish(dockspaceId);
        }

        ImGui::DockSpaceOverViewport(
            dockspaceId,
            viewport,
            ImGuiDockNodeFlags_PassthruCentralNode);
    }

    void EditorState::DrawToolbar(const StateContext& ctx)
    {
        if (!ImGui::BeginMainMenuBar())
            return;

        const bool sceneReady = m_gameplayState && m_gameplayState->HasScene() && !m_gameplayState->IsSceneLoading();
        if (ImGui::BeginMenu("File"))
        {
            if (ImGui::MenuItem("Save Scene", nullptr, false, sceneReady && !m_simulationEnabled))
                SaveCurrentScene();
            DrawLoadSceneMenu();
            if (ImGui::MenuItem("Rescan Assets"))
                RefreshAssets();
            ImGui::EndMenu();
        }

        ImGui::MenuItem("Audio", nullptr, &m_showAudio);
        if (ctx.imgui)
            ctx.imgui->DrawThemeMenu();
        if (ImGui::BeginMenu("RenderDoc"))
        {
            auto* renderer = dynamic_cast<DX12Renderer*>(ctx.renderer);
            const bool available = renderer && renderer->capture.Available();
            if (available && renderer->capture.UsesLocalFiles())
            {
                ImGui::SetNextItemWidth(190.0f);
                ImGui::InputText("Capture name", m_captureName.data(), m_captureName.size());
            }
            ImGui::Checkbox("Capture with interface", &m_captureWithUI);
            if (ImGui::MenuItem("Capture next frame", nullptr, false, available && !renderer->capture.Busy()))
                renderer->capture.Request(m_captureWithUI, m_captureName.data());
            if (!available)
                ImGui::TextDisabled("RenderDoc is unavailable. Check for renderdoc.dll next to UwU Engine.exe.");
            else if (!renderer->capture.LastPath().empty())
                ImGui::TextUnformatted(renderer->capture.LastPath().c_str());
            ImGui::EndMenu();
        }
#ifdef UWU_CRASH_DEMO
        if (sceneReady && m_simulationEnabled)
        {
            constexpr const char* divide = "Divide by zero";
            constexpr const char* access = "Access violation";
            constexpr const char* assertion = "Assertion failure";
            const auto& style = ImGui::GetStyle();
            const float width = ImGui::CalcTextSize(divide).x + ImGui::CalcTextSize(access).x
                + ImGui::CalcTextSize(assertion).x + 6 * style.FramePadding.x + 2 * style.ItemSpacing.x;
            const float right = ImGui::GetWindowWidth() - style.WindowPadding.x;
            const bool compact = right - width < ImGui::GetCursorPosX();
            const float menuWidth = ImGui::CalcTextSize("Crash tests").x + 2 * style.ItemSpacing.x;
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right - (compact ? menuWidth : width)));
            if (!compact || ImGui::BeginMenu("Crash tests"))
            {
                const auto clicked = [compact](const char* label) {
                    return compact ? ImGui::MenuItem(label) : ImGui::Button(label);
                };
                if (clicked(divide))
                {
                    UWU_ENGINE_INFO("Scene={} action=DemoDivideByZero", m_gameplayState->GetScenePath());
                    volatile int zero = 0;
                    DemoDivideByZero(zero);
                }
                if (clicked(access))
                {
                    UWU_ENGINE_INFO("Scene={} action=DemoAccessViolation", m_gameplayState->GetScenePath());
                    int* volatile invalid = nullptr;
                    DemoAccessViolation(invalid);
                }
                if (clicked(assertion))
                {
                    UWU_ENGINE_INFO("Scene={} action=DemoAssertionFailure assertion=HasScene()==false",
                        m_gameplayState->GetScenePath());
                    DemoAssertionFailure(!m_gameplayState->HasScene());
                }
                if (compact) ImGui::EndMenu();
            }
        }
#endif
        ImGui::EndMainMenuBar();

        const float height = ImGui::GetFrameHeight() + 2.0f * ImGui::GetStyle().WindowPadding.y;
        if (ImGui::BeginViewportSideBar("##EditorOptions", ImGui::GetMainViewport(), ImGuiDir_Up,
            height, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar))
        {
            if (m_gameplayState)
            {
                bool debugDraw = m_gameplayState->IsPhysicsDebugVisible();
                if (ImGui::Checkbox("Debug Draw", &debugDraw))
                    m_gameplayState->SetPhysicsDebugVisible(debugDraw);
            }
            if (ctx.renderer)
            {
                if (m_gameplayState) ImGui::SameLine();
                bool vsync = ctx.renderer->IsVSyncEnabled();
                if (ImGui::Checkbox("VSync", &vsync))
                    ctx.renderer->SetVSyncEnabled(vsync);
            }
            if (m_gameplayState)
            {
                ImGui::SameLine();
                bool parallelMaterials = m_gameplayState->ParallelMaterials();
                if (ImGui::Checkbox("Parallel material preparation (F8)", &parallelMaterials))
                    m_gameplayState->SetParallelMaterials(parallelMaterials);
                ImGui::SameLine();
                bool spatialCulling = m_gameplayState->IsSpatialCullingEnabled();
                if (ImGui::Checkbox("Spatial Grid", &spatialCulling))
                    m_gameplayState->SetSpatialCullingEnabled(spatialCulling);
            }
        }
        ImGui::End();
    }

    void EditorState::SaveCurrentScene()
    {
        if (!m_gameplayState)
        {
            UWU_ENGINE_WARN("[Editor] Cannot save scene: gameplay state is unavailable");
            return;
        }

        const auto& path = m_gameplayState->GetScenePath();
        if (path.empty()) return;

        if (m_gameplayState->SaveSceneToFile(path))
        {
            UWU_ENGINE_INFO("[Editor] Scene saved to '{}'", path);
            RefreshAssets();
        }
        else
        {
            UWU_ENGINE_WARN("[Editor] Failed to save scene '{}'", path);
        }
    }

    void EditorState::TogglePlayMode()
    {
        m_cameraDrag = false;
        if (!m_gameplayState)
            return;

        if (!m_simulationEnabled)
        {
            auto snapshot = SceneSerializer::Capture(m_gameplayState->GetWorld());
            if (!m_gameplayState->Scripts().ValidateScene(snapshot)) return;
            m_playSnapshot = std::move(snapshot);
            m_gameplayState->SetScriptPlay(true);
            m_simulationEnabled = true;
            UWU_ENGINE_INFO("[Editor] Play mode enabled");
            return;
        }

        // Restore in Update, after the frame using the current drawables has finished.
        m_simulationEnabled = false;
        m_gameplayState->SetScriptPlay(false);
        UWU_ENGINE_INFO("[Editor] Returning to edit mode");
    }

    void EditorState::DrawLoadSceneMenu()
    {
        if (!ImGui::BeginMenu("Load Scene"))
            return;

        bool hasScenes = false;
        for (const auto& path : m_assetEntries)
        {
            if (!IsSceneAssetPath(path))
                continue;

            hasScenes = true;
            const std::string label = ToAssetLabel(m_assetsRoot, path);
            const bool selected = m_gameplayState && path == m_gameplayState->GetScenePath();
            if (ImGui::MenuItem(label.c_str(), nullptr, selected))
                QueueSceneLoad(path);
        }

        if (!hasScenes)
            ImGui::MenuItem("No scene files found", nullptr, false, false);

        ImGui::EndMenu();
    }

    void EditorState::DrawSceneWindow(const StateContext& ctx, World& world)
    {
        ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImVec2 scenePos = viewport->WorkPos;
        ImVec2 sceneSize = viewport->WorkSize;

        if (ImGuiDockNode* sceneNode = ImGui::DockBuilderGetNode(m_sceneDockNodeId))
        {
            scenePos = sceneNode->Pos;
            sceneSize = sceneNode->Size;
        }

        ImDrawList* drawList = ImGui::GetForegroundDrawList();
        drawList->AddRect(
            scenePos,
            ImVec2(scenePos.x + sceneSize.x, scenePos.y + sceneSize.y),
            IM_COL32(85, 95, 110, 160));
        drawList->AddText(
            ImVec2(scenePos.x + 8.0f, scenePos.y + 8.0f),
            IM_COL32(210, 215, 225, 220),
            "Scene");

        const ImGuiWindowFlags overlayFlags =
            ImGuiWindowFlags_NoDocking
            | ImGuiWindowFlags_NoDecoration
            | ImGuiWindowFlags_AlwaysAutoResize
            | ImGuiWindowFlags_NoSavedSettings;

        const ImVec2 controlsPos{ scenePos.x + 8.0f, scenePos.y + 28.0f };
        ImGui::SetNextWindowPos(controlsPos, ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.78f);
        ImGui::Begin("Scene Playback", nullptr, overlayFlags);

        ImGui::BeginDisabled(!m_gameplayState->HasScene() || m_gameplayState->IsSceneLoading());
        if (ImGui::Button(m_simulationEnabled ? "Edit" : "Play", ImVec2(64.0f, 0.0f)))
            TogglePlayMode();
        if (m_simulationEnabled)
        {
            ImGui::SameLine();
            if (ImGui::Button("Reload + Restart"))
                m_gameplayState->Scripts().RequestReload(ctx.jobs, false);
        }
        ImGui::EndDisabled();
        const float toolsX = controlsPos.x + ImGui::GetWindowWidth() + ImGui::GetStyle().ItemSpacing.x;
        ImGui::End();

        ImGui::SetNextWindowPos({ toolsX, controlsPos.y }, ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.78f);
        ImGui::Begin("Scene Controls", nullptr, overlayFlags);
        ImGui::RadioButton("Move", &m_gizmoOperation, 0);
        ImGui::SameLine();
        ImGui::RadioButton("Rotate", &m_gizmoOperation, 1);
        ImGui::SameLine();
        ImGui::RadioButton("Scale", &m_gizmoOperation, 2);
        ImGui::SameLine();
        ImGui::RadioButton("Local", &m_gizmoMode, 0);
        ImGui::SameLine();
        ImGui::RadioButton("World", &m_gizmoMode, 1);
        ImGui::SameLine();
        ImGui::Checkbox("Snap", &m_gizmoSnap);
        if (m_gizmoSnap)
        {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(140.0f);
            if (m_gizmoOperation == 1)
                ImGui::DragFloat("##RotationSnap", &m_rotationSnapDegrees, 0.5f, 0.01f, 360.0f,
                    "%.2f deg", ImGuiSliderFlags_AlwaysClamp);
            else
                ImGui::DragFloat3("##SnapValues", m_gizmoSnapValues, 0.01f, 0.001f, 100.0f);
        }

        ImGui::End();

        constexpr float margin = 8.0f;
        const float barWidth = sceneSize.x - 2.0f * margin;
        if (m_simulationEnabled && barWidth >= ImGui::GetStyle().WindowMinSize.x
            && !m_gameplayState->Scripts().GameText().empty())
        {
            ImGui::SetNextWindowPos({ scenePos.x + margin, scenePos.y + sceneSize.y - margin },
                ImGuiCond_Always, { 0.0f, 1.0f });
            ImGui::SetNextWindowSize({ barWidth, 0.0f }, ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.78f);
            if (ImGui::Begin("Scene Script Text", nullptr,
                overlayFlags | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing))
                ImGui::TextWrapped("%s", m_gameplayState->Scripts().GameText().c_str());
            ImGui::End();
        }

        if (!m_prefab) DrawSceneGizmos(ctx, world, scenePos, sceneSize);
    }

    void EditorState::DrawSceneGizmos(const StateContext& ctx, World& world, const ImVec2& scenePos, const ImVec2& sceneSize)
    {
        if (sceneSize.x <= 1.0f || sceneSize.y <= 1.0f)
            return;

        const auto camera = BuildCameraView(world, ctx.renderer);
        if (!camera.enabled)
            return;

        ImGuiViewport* viewport = ImGui::GetMainViewport();
        const ImVec2 renderPos = viewport->Pos;
        const ImVec2 renderSize = ctx.renderer
            ? ImVec2(static_cast<float>(ctx.renderer->GetWidth()), static_cast<float>(ctx.renderer->GetHeight()))
            : viewport->Size;

        const Matrix4& view = camera.viewMatrix;
        const Matrix4& projection = camera.projectionMatrix;

        if (!m_simulationEnabled)
            DrawLightGizmos(world, m_selectedEntity, projection * view, renderPos, renderSize, scenePos, sceneSize);

        if (m_selectedEntity == kInvalidEntity || !world.IsAlive(m_selectedEntity)) return;
        auto* selectedTransform = world.GetComponent<TransformComponent>(m_selectedEntity);
        if (!selectedTransform) return;
        // Manipulate a rigid frame at the world pivot. Passing a scaled model
        // through a rotation decomposition would lose mirrored scales and turns.
        Matrix4 parent{ 1.0f }, parentRotation{ 1.0f };
        const auto* hierarchy = world.GetComponent<HierarchyComponent>(m_selectedEntity);
        if (hierarchy && hierarchy->parent != kInvalidEntity && world.IsAlive(hierarchy->parent))
        {
            if (const auto* t = world.GetComponent<TransformComponent>(hierarchy->parent))
            {
                parent = BuildWorldTransformMatrix(world, hierarchy->parent, *t);
                if (std::abs(glm::determinant(parent)) < 1e-12f) return;
                parentRotation = RotationMatrix(DecomposeTransformMatrix(parent).rotation);
            }
        }
        Matrix4 model = parentRotation * RotationMatrix(selectedTransform->rotation);
        model[3] = parent * Vector4{ selectedTransform->position, 1.0f };
        if (m_gizmoOperation == 2)
            model = glm::scale(model, glm::abs(selectedTransform->scale));

        ImGuizmo::SetDrawlist(ImGui::GetForegroundDrawList());
        ImGuizmo::SetRect(renderPos.x, renderPos.y, renderSize.x, renderSize.y);
        ImGuizmo::SetOrthographic(camera.camera.orthographic);
        const float* snap = m_gizmoOperation == 1 ? &m_rotationSnapDegrees : m_gizmoSnapValues;
        if (!ImGuizmo::Manipulate(
                glm::value_ptr(view), glm::value_ptr(projection), ToGizmoOperation(m_gizmoOperation),
                m_gizmoMode == 0 ? ImGuizmo::LOCAL : ImGuizmo::WORLD, glm::value_ptr(model),
                nullptr, m_gizmoSnap ? snap : nullptr))
            return;

        if (m_gizmoOperation == 0)
        {
            const Vector4 position = glm::inverse(parent) * model[3];
            selectedTransform->x = position.x;
            selectedTransform->y = position.y;
            selectedTransform->z = position.z;
        }
        else if (m_gizmoOperation == 1)
        {
            const Matrix4 local = glm::transpose(parentRotation) * model;
            selectedTransform->rotation = EulerAnglesXYZ(local, selectedTransform->rotation);
        }
        else
        {
            selectedTransform->scaleX = std::copysign(Length(Vector3{ model[0] }), selectedTransform->scaleX);
            selectedTransform->scaleY = std::copysign(Length(Vector3{ model[1] }), selectedTransform->scaleY);
            selectedTransform->scaleZ = std::copysign(Length(Vector3{ model[2] }), selectedTransform->scaleZ);
        }
    }

    void EditorState::DrawHierarchy(World& world)
    {
        UWU_PROFILE_ZONE("Editor hierarchy");
        if (!ImGui::Begin("Hierarchy"))
        {
            ImGui::End();
            return;
        }

        if (ImGui::Button("Create Empty") && LeavePrefab())
        {
            const EntityId entity = world.CreateEntity();
            world.AddComponent<TagComponent>(entity, TagComponent{ "New Entity" });
            world.AddComponent<TransformComponent>(entity);
            m_selectedEntity = entity;
        }
        ImGui::SameLine();
        ImGui::Text("Selected: %u", m_selectedEntity);

        ImGui::Separator();
        const auto entities = world.GetEntities();
        if (world.ComponentCount<HierarchyComponent>() == 0)
        {
            ImGuiListClipper rows;
            rows.Begin(static_cast<int>(entities.size()));
            while (rows.Step())
                for (int i = rows.DisplayStart; i < rows.DisplayEnd; ++i)
                    DrawEntityNode(world, entities[i]);
        }
        else
        {
            for (EntityId entity : entities)
            {
                const auto* hierarchy = world.GetComponent<HierarchyComponent>(entity);
                if (!hierarchy || hierarchy->parent == kInvalidEntity)
                    DrawEntityNode(world, entity);
            }
        }

        ImGui::End();
    }

    void EditorState::DrawEntityNode(World& world, EntityId entity)
    {
        const auto* hierarchy = world.GetComponent<HierarchyComponent>(entity);
        const std::string label = std::format("{}##entity_{}",
            EntityDisplayName(world, entity),
            entity);

        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (m_selectedEntity == entity)
            flags |= ImGuiTreeNodeFlags_Selected;
        if (!hierarchy || hierarchy->children.empty())
            flags |= ImGuiTreeNodeFlags_Leaf;

        const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
        if (ImGui::IsItemClicked() && LeavePrefab())
            m_selectedEntity = entity;

        if (open)
        {
            if (hierarchy)
            {
                for (EntityId child : hierarchy->children)
                {
                    if (world.IsAlive(child))
                        DrawEntityNode(world, child);
                }
            }
            ImGui::TreePop();
        }
    }

    void EditorState::DrawScriptInspector(World& world, EntityId entity, bool readOnly)
    {
        auto* component = world.GetComponent<ScriptComponent>(entity);
        if (!ImGui::CollapsingHeader("Lua behavior", component ? ImGuiTreeNodeFlags_DefaultOpen : 0)) return;

        ImGui::BeginDisabled(readOnly);
        if (ImGui::BeginCombo(InspectorField("Module").c_str(), component ? component->module.c_str() : "<none>"))
        {
            if (ImGui::Selectable("<none>", !component) && component)
            {
                world.RemoveComponent<ScriptComponent>(entity);
                component = nullptr;
            }
            for (const auto& file : m_assetEntries)
            {
                if (file.extension() != ".lua") continue;
                const auto module = file.lexically_relative(m_assetsRoot).generic_string();
                if (!module.starts_with("Scripts/") || !m_gameplayState->Scripts().Schema(module)) continue;
                const bool selected = component && module == component->module;
                if (ImGui::Selectable(module.c_str(), selected) && !selected)
                    component = &world.AddComponent<ScriptComponent>(entity, ScriptComponent{ module, {} });
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        if (!component) return;

        auto& script = *component;
        const auto* schema = m_gameplayState->Scripts().Schema(script.module);
        if (!schema) { ImGui::TextUnformatted("Module unavailable. See Console."); return; }
        ImGui::BeginDisabled(readOnly);
        for (const auto& [name, spec] : *schema)
        {
            auto saved = script.fields.find(name);
            ScriptValue value = spec.initial;
            if (saved != script.fields.end())
            {
                if (saved->second.index() == value.index()) value = saved->second;
                else ImGui::Text("Invalid saved type for %s", name.c_str());
            }
            ImGui::PushID(name.c_str());
            const bool reset = InspectorFieldHeader(name.c_str(), saved != script.fields.end() ? "Use Lua default" : nullptr);
            if (reset) value = spec.initial;
            bool changed = false;
            if (auto* n = std::get_if<double>(&value))
            {
                changed = ImGui::SliderScalar("##value", ImGuiDataType_Double, n, &*spec.minimum, &*spec.maximum,
                    spec.integer ? "%.0f" : "%.2f", ImGuiSliderFlags_AlwaysClamp);
                if (changed && spec.integer) *n = std::round(*n);
            }
            else if (auto* b = std::get_if<bool>(&value)) changed = ImGui::Checkbox("##value", b);
            else
            {
                auto& str = std::get<std::string>(value);
                if (!spec.choices.empty())
                {
                    if (ImGui::BeginCombo("##value", str.c_str()))
                    {
                        for (const auto& option : spec.choices)
                            if (ImGui::Selectable(option.c_str(), option == str)) { str = option; changed = true; }
                        ImGui::EndCombo();
                    }
                }
                else
                {
                    std::vector<char> buffer(str.size() + 256);
                    std::copy(str.begin(), str.end(), buffer.begin());
                    changed = ImGui::InputText("##value", buffer.data(), buffer.size());
                    if (changed) str = buffer.data();
                }
            }
            ImGui::PopID();
            if (reset) script.fields.erase(name);
            else if (changed) script.fields[name] = std::move(value);
        }
        ImGui::EndDisabled();
    }

    bool EditorState::LeavePrefab()
    {
        if (!m_prefab) return true;
        if (!SceneSerializer::Matches(m_prefab->world, m_prefab->initial))
        {
            m_prefab->error = "Save or discard your prefab changes first.";
            ImGui::SetWindowFocus("Inspector");
            return false;
        }
        m_prefab.reset();
        return true;
    }

    void EditorState::OpenPrefab(const std::filesystem::path& path, bool addToScene)
    {
        if (!LeavePrefab()) return;

        try
        {
            const auto modified = std::filesystem::last_write_time(path);
            std::optional<ScriptComponent> script;
            const auto source = SceneSerializer::ReadPrefab(path, script);
            std::string error;
            if (!m_gameplayState->Scripts().ValidateScene(source, &error))
                throw std::runtime_error(error);

            if (addToScene)
            {
                auto& world = m_gameplayState->GetWorld();
                const auto entity = world.ReserveEntity();
                SceneSerializer::ApplyPrefab(world, entity, source, m_gameplayState->m_shaderPath);
                m_selectedEntity = entity;
            }
            else
            {
                PrefabEdit draft;
                draft.path = path;
                draft.modified = modified;
                draft.entity = draft.world.ReserveEntity();
                SceneSerializer::ApplyPrefab(draft.world, draft.entity, source, {});
                draft.initial = SceneSerializer::Capture(draft.world);
                m_prefab = std::move(draft);
            }
            ImGui::SetWindowFocus("Inspector");
            m_assetError.clear();
        }
        catch (const std::exception& e)
        {
            m_assetError = std::format("{}: {}", path.filename().string(), e.what());
            UWU_ENGINE_ERROR("[Editor] {}", m_assetError);
        }
    }

    bool EditorState::SavePrefabChanges()
    {
        auto& draft = *m_prefab;
        try
        {
            if (std::filesystem::last_write_time(draft.path) != draft.modified)
                throw std::runtime_error("File changed on disk. Discard and reopen to load it.");

            const auto snapshot = SceneSerializer::Capture(draft.world);
            std::string error;
            if (!m_gameplayState->Scripts().ValidateScene(snapshot, &error))
                throw std::runtime_error(error);
            SceneSerializer::SavePrefab(draft.path, draft.initial, snapshot);
            UWU_ENGINE_INFO("[Editor] Saved prefab '{}'", draft.path.string());
            return true;
        }
        catch (const std::exception& e)
        {
            draft.error = e.what();
            UWU_ENGINE_ERROR("[Editor] Cannot save prefab '{}': {}", draft.path.string(), draft.error);
            return false;
        }
    }

    void EditorState::DrawInspector(World& world)
    {
        if (!ImGui::Begin("Inspector"))
        {
            ImGui::End();
            return;
        }

        if (m_prefab)
        {
            const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
            const bool compact = width < ImGui::CalcTextSize("Discard prefab changes").x
                + 2.0f * ImGui::GetStyle().FramePadding.x;
            const bool save = BlueButton(compact ? "Save" : "Save prefab changes", ImVec2(width, 0));
            if (compact && ImGui::IsItemHovered()) ImGui::SetTooltip("Save prefab changes");
            ImGui::SameLine();
            const bool discard = ImGui::Button(compact ? "Discard" : "Discard prefab changes", ImVec2(-1, 0));
            if (compact && ImGui::IsItemHovered()) ImGui::SetTooltip("Discard prefab changes");
            if (discard || (save && SavePrefabChanges()))
                m_prefab.reset();
        }

        if (m_prefab)
        {
            auto& draft = *m_prefab;
            ImGui::TextWrapped("Prefab: %s", draft.path.filename().string().c_str());
            if (!draft.error.empty()) ImGui::TextWrapped("%s", draft.error.c_str());
            ImGui::Separator();
            ImGui::PushID(draft.path.string().c_str());
            if (ImGui::BeginChild("PrefabComponents"))
                DrawEntityInspector(draft.world, draft.entity, true);
            ImGui::EndChild();
            ImGui::PopID();
        }
        else if (m_selectedEntity != kInvalidEntity && world.IsAlive(m_selectedEntity))
        {
            DrawEntityInspector(world, m_selectedEntity, false);
            ImGui::Separator();
            if (ImGui::Button("Delete Entity"))
            {
                QueueDestroyEntity(m_selectedEntity);
                m_selectedEntity = kInvalidEntity;
            }
        }
        else ImGui::TextUnformatted("No entity selected");

        ImGui::End();
    }

    void EditorState::DrawEntityInspector(World& world, EntityId entity, bool prefab)
    {
        if (auto* tag = world.GetComponent<TagComponent>(entity))
        {
            std::array<char, 128> buffer{};
            const size_t copyLength = (std::min)(buffer.size() - 1, tag->name.size());
            std::copy_n(tag->name.c_str(), copyLength, buffer.data());
            if (ImGui::InputText(InspectorField("Name").c_str(), buffer.data(), buffer.size()))
                tag->name = buffer.data();
        }
        else if (ImGui::Button("Add Tag"))
        {
            world.AddComponent<TagComponent>(entity, TagComponent{ "Entity" });
        }

        ImGui::Separator();
        if (auto* transform = world.GetComponent<TransformComponent>(entity))
            DrawTransform(*transform);
        ImGui::PushID("LuaBehavior");
        DrawScriptInspector(world, entity, !prefab && m_simulationEnabled);
        ImGui::PopID();

        if (auto* mesh = world.GetComponent<MeshRendererComponent>(entity))
        {
            if (ImGui::CollapsingHeader("Mesh Renderer", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::Text("Vertices: %zu", mesh->mesh.vertices.size());
                ImGui::Text("Indices: %zu", mesh->mesh.indices.size());
                ImGui::TextWrapped("Mesh: %s", mesh->meshResourcePath.empty() ? "<embedded>" : mesh->meshResourcePath.c_str());
                ImGui::TextWrapped("Material: %s", mesh->materialResourcePath.empty() ? "<embedded>" : mesh->materialResourcePath.c_str());
                DrawMeshAssetPicker(*mesh);
                ImGui::SameLine();
                DrawMaterialAssetPicker(*mesh);
                if (mesh->meshResourcePath.empty())
                    DrawPrimitivePicker(*mesh);
                else
                {
                    ImGui::Checkbox("Auto Center", &mesh->autoCenter);
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Center the mesh bounds on this Transform. Off uses the file origin.\nColliders and children stay in place.");
                }
                // The material editor writes external assets immediately. Only edit local values in a draft.
                if (!prefab) DrawMaterialEditor(*mesh);
                else if (mesh->materialResourcePath.empty())
                    ImGui::ColorEdit4(InspectorField("Base color").c_str(), &mesh->material.baseColor.r);
                if (ImGui::Button("Remove Mesh Renderer"))
                {
                    if (prefab) world.RemoveComponent<MeshRendererComponent>(entity);
                    else QueueRemoveMeshRenderer(entity);
                }
            }
        }

        if (auto* a = world.GetComponent<AudioSourceComponent>(entity);
            a && ImGui::CollapsingHeader("Audio Source", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::PushID("AudioSource");
            if (ImGui::BeginCombo(InspectorField("Clip").c_str(), a->clip.empty() ? "Select clip" : a->clip.c_str()))
            {
                for (const auto& file : m_assetEntries)
                {
                    auto ext = file.extension().string();
                    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                    if (ext != ".wav" && ext != ".flac" && ext != ".mp3") continue;
                    const auto utf8 = file.lexically_relative(m_assetsRoot).generic_u8string();
                    const std::string path(utf8.begin(), utf8.end());
                    if (ImGui::Selectable(path.c_str(), path == a->clip)) a->clip = path;
                }
                ImGui::EndCombo();
            }
            int bus = int(a->bus);
            if (ImGui::Combo(InspectorField("Bus").c_str(), &bus, "SFX\0Music\0")) a->bus = AudioBus(bus);
            ImGui::SliderFloat(InspectorField("Volume").c_str(), &a->volume, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderInt(InspectorField("Priority").c_str(), &a->priority, 0, 100, "%d", ImGuiSliderFlags_AlwaysClamp);
            ImGui::Checkbox(InspectorField("3D").c_str(), &a->spatial);
            if (a->spatial) ImGui::DragFloat(InspectorField("Radius").c_str(), &a->radius, 0.1f, 0.01f, 10000.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::Checkbox(InspectorField("Auto play").c_str(), &a->autoPlay);
            ImGui::Checkbox(InspectorField("Loop").c_str(), &a->loop);
            ImGui::Checkbox(InspectorField("Stream").c_str(), &a->stream);
            ImGui::Checkbox(InspectorField("Duck music").c_str(), &a->duck);
            if (!prefab && m_simulationEnabled)
            {
                if (ImGui::Button("Restart")) m_gameplayState->Audio().Play(entity);
                ImGui::SameLine();
                if (ImGui::Button("Stop")) m_gameplayState->Audio().StopSource(entity);
                ImGui::TextDisabled("Restart to apply source settings");
            }
            if (ImGui::Button("Remove Audio Source"))
            {
                if (!prefab) m_gameplayState->Audio().StopSource(entity);
                world.RemoveComponent<AudioSourceComponent>(entity);
            }
            ImGui::PopID();
        }
        if (auto* listener = world.GetComponent<AudioListenerComponent>(entity);
            listener && ImGui::CollapsingHeader("Audio Listener", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::Checkbox(InspectorField("Active listener").c_str(), &listener->active);
            if (ImGui::Button("Remove Audio Listener")) world.RemoveComponent<AudioListenerComponent>(entity);
        }

        if (auto* light = world.GetComponent<DirectionalLightComponent>(entity);
            light && ImGui::CollapsingHeader("Directional Light", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::PushID("DirectionalLight");
            ImGui::DragFloat3(InspectorField("Direction (world)").c_str(), &light->direction.x, 0.01f);
            if (LengthSquared(light->direction) <= 0.000001f)
                ImGui::TextWrapped("A zero direction emits no light.");
            ImGui::ColorEdit3(InspectorField("Color").c_str(), &light->color.x);
            ImGui::DragFloat(InspectorField("Intensity").c_str(), &light->intensity,
                0.01f, 0.0f, FLT_MAX, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            if (world.ComponentCount<DirectionalLightComponent>() > SceneLighting::MaxLights)
                ImGui::TextWrapped("Only the first %u directional lights by entity ID are used.", SceneLighting::MaxLights);
            if (ImGui::Button("Remove Directional Light"))
                world.RemoveComponent<DirectionalLightComponent>(entity);
            ImGui::PopID();
        }

        if (auto* camera = world.GetComponent<CameraComponent>(entity))
        {
            if (ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::Checkbox(InspectorField("Primary").c_str(), &camera->primary);
                ImGui::Checkbox(InspectorField("Orthographic").c_str(), &camera->orthographic);
                ImGui::DragFloat(InspectorField("Zoom").c_str(), &camera->zoom, 0.01f, 0.05f, 20.0f);
                ImGui::DragFloat(InspectorField("Near").c_str(), &camera->nearPlane, 0.01f, 0.001f, camera->farPlane);
                ImGui::DragFloat(InspectorField("Far").c_str(), &camera->farPlane, 1.0f, camera->nearPlane + 0.01f, 5000.0f);
                if (ImGui::Button("Remove Camera"))
                    world.RemoveComponent<CameraComponent>(entity);
            }
        }

        if (auto* body = world.GetComponent<RigidbodyComponent>(entity))
        {
            if (ImGui::CollapsingHeader("Rigidbody", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::DragFloat3(InspectorField("Velocity").c_str(), &body->velocity.x, 0.01f);
                ImGui::DragFloat(InspectorField("Mass").c_str(), &body->mass, 0.05f, 0.0f, 100.0f);
                bool useGravity = body->useGravity;
                if (ImGui::Checkbox(InspectorField("Use Gravity").c_str(), &useGravity))
                {
                    body->useGravity = useGravity;
                    if (!body->useGravity)
                    {
                        body->velocity.y = 0.0f;
                        body->acceleration.y = 0.0f;
                    }
                }
                ImGui::Checkbox(InspectorField("Static").c_str(), &body->isStatic);
                ImGui::DragFloat(InspectorField("Damping").c_str(), &body->linearDamping, 0.01f, 0.0f, 10.0f);
                if (ImGui::Button("Remove Rigidbody"))
                    world.RemoveComponent<RigidbodyComponent>(entity);
            }
        }

        if (auto* collider = world.GetComponent<ColliderComponent>(entity))
        {
            if (ImGui::CollapsingHeader("Collider", ImGuiTreeNodeFlags_DefaultOpen))
            {
                int type = static_cast<int>(collider->type);
                const char* types[] = { "Box", "Sphere" };
                if (ImGui::Combo(InspectorField("Type").c_str(), &type, types, IM_ARRAYSIZE(types)))
                    collider->type = static_cast<ColliderType>(type);
                ImGui::DragFloat3(InspectorField("Half Extents").c_str(), &collider->halfExtents.x, 0.01f, 0.01f, 100.0f);
                ImGui::DragFloat(InspectorField("Radius").c_str(), &collider->radius, 0.01f, 0.01f, 100.0f);
                ImGui::DragFloat3(InspectorField("Offset").c_str(), &collider->offset.x, 0.01f);
                ImGui::Checkbox(InspectorField("Trigger").c_str(), &collider->isTrigger);
                ImGui::DragFloat(InspectorField("Bounciness").c_str(), &collider->bounciness, 0.01f, 0.0f, 1.0f);
                ImGui::DragFloat(InspectorField("Friction").c_str(), &collider->friction, 0.01f, 0.0f, 1.0f);
                if (ImGui::Button("Remove Collider"))
                    world.RemoveComponent<ColliderComponent>(entity);
            }
        }

        if (auto* controller = world.GetComponent<PlayerControllerComponent>(entity))
        {
            if (ImGui::CollapsingHeader("Player Controller", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::TextUnformatted("Lua: ctx.move(entity, x, z), ctx.jump(entity)");
                const auto* body = world.GetComponent<RigidbodyComponent>(entity);
                if (!body || body->isStatic || !world.HasComponent<TransformComponent>(entity))
                    ImGui::TextWrapped("Movement requires a Transform and a dynamic Rigidbody.");
                else if (!world.HasComponent<ColliderComponent>(entity))
                    ImGui::TextWrapped("Add a Collider to detect ground for jumping.");
                ImGui::DragFloat(InspectorField("Move Speed").c_str(), &controller->moveSpeed, 0.01f, 0.0f, 20.0f);
                ImGui::DragFloat(InspectorField("Jump Speed").c_str(), &controller->jumpSpeed, 0.01f, 0.0f, 30.0f);
                if (ImGui::Button("Remove Player Controller"))
                    world.RemoveComponent<PlayerControllerComponent>(entity);
            }
        }

        if (auto* hierarchy = world.GetComponent<HierarchyComponent>(entity))
            DrawHierarchyComponent(world, entity, *hierarchy);

        DrawComponentButtons(world, entity, prefab);
    }

    void EditorState::DrawTransform(TransformComponent& transform)
    {
        if (!ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen))
            return;

        ImGui::DragFloat3(InspectorField("Position").c_str(), &transform.x, 0.01f);
        ImGui::DragFloat3(InspectorField("Scale").c_str(), &transform.scaleX, 0.01f, 0.001f, 100.0f);
        auto degrees = transform.GetRotationDegrees();
        if (ImGui::DragFloat3(InspectorField("Rotation (deg)").c_str(), glm::value_ptr(degrees),
                0.5f, 0.0f, 0.0f, "%.2f"))
            transform.SetRotationDegrees(degrees);
    }

    void EditorState::DrawComponentButtons(World& world, EntityId entity, bool prefab)
    {
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        if (ImGui::Button("Add Component", ImVec2(-1, ImGui::GetFrameHeight() * 1.35f)))
            ImGui::OpenPopup("AddComponentPopup");

        if (ImGui::BeginPopup("AddComponentPopup"))
        {
            const bool hasTransform = world.HasComponent<TransformComponent>(entity);
            const bool hasMeshRenderer = world.HasComponent<MeshRendererComponent>(entity);
            const bool hasRigidbody = world.HasComponent<RigidbodyComponent>(entity);
            const bool hasCollider = world.HasComponent<ColliderComponent>(entity);
            const bool hasCamera = world.HasComponent<CameraComponent>(entity);
            if (ImGui::MenuItem("Add Directional Light", nullptr, false, !world.HasComponent<DirectionalLightComponent>(entity)))
                world.AddComponent<DirectionalLightComponent>(entity);
            if (ImGui::MenuItem("Add Audio Source", nullptr, false, !world.HasComponent<AudioSourceComponent>(entity)))
            {
                EnsureTransform(world, entity);
                world.AddComponent<AudioSourceComponent>(entity);
            }
            if (ImGui::MenuItem("Add Audio Listener", nullptr, false, !world.HasComponent<AudioListenerComponent>(entity)))
            {
                EnsureTransform(world, entity);
                world.AddComponent<AudioListenerComponent>(entity);
            }
            const bool hasController = world.HasComponent<PlayerControllerComponent>(entity);
            const bool hasHierarchy = world.HasComponent<HierarchyComponent>(entity);

            if (ImGui::MenuItem(hasTransform ? "Transform already exists" : "Add Transform", nullptr, false, !hasTransform))
                EnsureTransform(world, entity);
            if (ImGui::MenuItem(hasMeshRenderer ? "Mesh Renderer already exists" : "Add Mesh Renderer", nullptr, false, !hasMeshRenderer))
                AddDefaultMeshRenderer(world, entity);
            if (ImGui::MenuItem(hasRigidbody ? "Rigidbody already exists" : "Add Rigidbody", nullptr, false, !hasRigidbody))
            {
                EnsureTransform(world, entity);
                world.AddComponent<RigidbodyComponent>(entity);
            }
            if (ImGui::MenuItem(hasCollider ? "Collider already exists" : "Add Collider", nullptr, false, !hasCollider))
            {
                EnsureTransform(world, entity);
                world.AddComponent<ColliderComponent>(entity);
            }
            if (ImGui::MenuItem(hasCamera ? "Camera already exists" : "Add Camera", nullptr, false, !hasCamera))
            {
                EnsureTransform(world, entity);
                world.AddComponent<CameraComponent>(entity);
            }
            if (ImGui::MenuItem(hasController ? "Player Controller already exists" : "Add Player Controller", nullptr, false, !hasController))
            {
                EnsureTransform(world, entity);
                if (!world.HasComponent<RigidbodyComponent>(entity))
                    world.AddComponent<RigidbodyComponent>(entity);
                world.AddComponent<PlayerControllerComponent>(entity);
            }
            if (!prefab && ImGui::MenuItem(hasHierarchy ? "Hierarchy already exists" : "Add Hierarchy", nullptr, false, !hasHierarchy))
                world.AddComponent<HierarchyComponent>(entity);
            ImGui::EndPopup();
        }
    }

    void EditorState::DrawHierarchyComponent(World& world, EntityId entity, HierarchyComponent& hierarchy)
    {
        if (!ImGui::CollapsingHeader("Hierarchy", ImGuiTreeNodeFlags_DefaultOpen))
            return;

        const std::string parentName = EntityDisplayName(world, hierarchy.parent);
        if (ImGui::BeginCombo(InspectorField("Parent").c_str(), parentName.c_str()))
        {
            if (ImGui::Selectable("<none>", hierarchy.parent == kInvalidEntity))
                SetEntityParent(world, entity, kInvalidEntity);

            for (EntityId candidate : world.GetEntities())
            {
                if (candidate == entity || IsDescendantOf(world, candidate, entity))
                    continue;

                const std::string candidateName = EntityDisplayName(world, candidate);
                if (ImGui::Selectable(candidateName.c_str(), hierarchy.parent == candidate))
                    SetEntityParent(world, entity, candidate);
            }
            ImGui::EndCombo();
        }

        size_t aliveChildren = 0;
        const std::vector<EntityId> children = hierarchy.children;
        for (EntityId child : children)
            if (world.IsAlive(child))
                ++aliveChildren;
        ImGui::Text("Children: %zu", aliveChildren);

        for (EntityId child : children)
        {
            if (!world.IsAlive(child))
                continue;

            const std::string childName = EntityDisplayName(world, child);
            ImGui::BulletText("%s", childName.c_str());
            ImGui::SameLine();
            ImGui::PushID(static_cast<int>(child));
            if (ImGui::SmallButton("Select"))
                m_selectedEntity = child;
            ImGui::SameLine();
            if (ImGui::SmallButton("Unparent"))
                SetEntityParent(world, child, kInvalidEntity);
            ImGui::PopID();
        }

        if (ImGui::Button("Remove Hierarchy"))
            RemoveHierarchyComponent(world, entity);
    }

    void EditorState::DrawMeshAssetPicker(MeshRendererComponent& mesh)
    {
        if (ImGui::Button("Select Mesh"))
            ImGui::OpenPopup("MeshAssetPicker");

        if (!ImGui::BeginPopup("MeshAssetPicker"))
            return;

        if (ImGui::Selectable("<embedded>", mesh.meshResourcePath.empty()) && !mesh.meshResourcePath.empty())
            RenderResourceBinder::SetMeshSource(mesh, {});

        for (const auto& path : m_assetEntries)
        {
            if (!IsMeshAssetPath(path))
                continue;

            const std::string label = ToAssetLabel(m_assetsRoot, path);
            const std::string normalizedPath = path.lexically_normal().string();
            if (ImGui::Selectable(label.c_str(), mesh.meshResourcePath == normalizedPath))
                RenderResourceBinder::SetMeshSource(mesh, normalizedPath);
        }
        ImGui::EndPopup();
    }

    void EditorState::DrawPrimitivePicker(MeshRendererComponent& mesh)
    {
        if (!ImGui::BeginCombo(InspectorField("Primitive").c_str(), PrimitiveToString(mesh.embeddedPrimitive)))
            return;

        for (const auto& option : kEmbeddedPrimitives)
        {
            const bool selected = mesh.embeddedPrimitive == option.type;
            if (ImGui::Selectable(option.name, selected) && !selected)
            {
                mesh.embeddedPrimitive = option.type;
                RenderResourceBinder::SetMeshSource(mesh, {});
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }

    void EditorState::DrawMaterialAssetPicker(MeshRendererComponent& mesh)
    {
        if (ImGui::Button("Select Material"))
            ImGui::OpenPopup("MaterialAssetPicker");

        if (!ImGui::BeginPopup("MaterialAssetPicker"))
            return;

        if (ImGui::Selectable("<embedded>", mesh.materialResourcePath.empty()))
        {
            mesh.material = MaterialDesc{};
            SetMaterialResourcePath(mesh, {});
        }

        for (const auto& path : m_assetEntries)
        {
            if (!IsMaterialAssetPath(path))
                continue;

            const std::string label = ToAssetLabel(m_assetsRoot, path);
            const std::string normalizedPath = path.lexically_normal().string();
            if (ImGui::Selectable(label.c_str(), mesh.materialResourcePath == normalizedPath))
                SetMaterialResourcePath(mesh, path);
        }
        ImGui::EndPopup();
    }

    void EditorState::AddDefaultMeshRenderer(World& world, EntityId entity)
    {
        EnsureTransform(world, entity);

        MaterialDesc material;
        material.baseColor = Color4{ 0.70f, 0.82f, 1.0f, 1.0f };
        material.shaderPath = FindFallbackShaderPath(world);

        world.AddComponent<MeshRendererComponent>(
            entity,
            MeshRendererComponent{
                MeshFactory::CreatePrimitive(PrimitiveType::Box),
                std::move(material)
            });
    }

    void EditorState::DrawMaterialEditor(MeshRendererComponent& mesh)
    {
        using Json = nlohmann::json;
        namespace fs = std::filesystem;
        const fs::path file = mesh.materialResourcePath;
        auto save = [&](const fs::path& target, const Json& doc, bool replace)
        {
            fs::create_directories(target.parent_path());
            const fs::path temp = target.wstring() + L".tmp";
            {
                std::ofstream out(temp, std::ios::trunc);
                out.exceptions(std::ios::failbit | std::ios::badbit);
                out << doc.dump(2) << '\n';
                out.close();
            }
            if (!MoveFileExW(temp.c_str(), target.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0))
            {
                const auto error = GetLastError();
                std::error_code ignored;
                fs::remove(temp, ignored);
                throw std::system_error(error, std::system_category(), "Save " + target.string());
            }
            m_materialEditorError.clear();
        };
        // Merge each committed edit into the current file, retaining unrelated overrides.
        auto edit = [&](auto change)
        {
            std::ifstream input(file);
            auto doc = Json::parse(input);
            input.close();
            change(doc);
            save(file, doc, true);
            mesh.materialResource = ResourceManager::Instance().LoadMaterialAsync(file.string(), true);
            mesh.materialResourceApplied = mesh.materialLoadFailedLogged = false;
            mesh.InvalidateDrawable();
        };

        try
        {
            ImGui::InputText(InspectorField("Instance name").c_str(), m_instanceName.data(), m_instanceName.size());
            if (ImGui::Button("Create and assign material"))
            {
                const fs::path name = fs::u8path(m_instanceName.data());
                if (name.empty() || name.has_parent_path() || name.has_root_path()
                    || name.string().find_first_of(R"(<>:"/\|?*)") != std::string::npos)
                    throw std::runtime_error("Enter a file name");
                const auto target = m_assetsRoot / "Materials" / fs::path(name).concat(L".material.json");
                Json doc = Json::object();
                if (!file.empty()) doc["parent"] = fs::relative(file, target.parent_path()).generic_string();
                else
                {
                    doc["shaderPath"] = fs::relative(mesh.material.shaderPath, target.parent_path()).generic_string();
                    const auto& c = mesh.material.baseColor;
                    doc["color"] = {c.r, c.g, c.b, c.a};
                    if (!mesh.material.texturePath.empty())
                        doc["texturePath"] = fs::relative(mesh.material.texturePath, target.parent_path()).generic_string();
                }
                save(target, doc, false);
                SetMaterialResourcePath(mesh, target);
                RefreshAssets();
                return;
            }
            if (file.empty())
            {
                ImGui::ColorEdit4(InspectorField("Base color").c_str(), &mesh.material.baseColor.r);
            }
            else if (mesh.drawable && mesh.materialResourceApplied)
            {
                const auto& layout = mesh.drawable->GetMaterialLayout();
                for (const auto& field : layout.fields)
                {
                    ImGui::PushID(mesh.materialResourcePath.c_str());
                    ImGui::PushID(field.name.c_str());
                    const bool color = field.name == "baseColor" && field.count == 4;
                    auto values = field.defaults;
                    if (color)
                    {
                        const auto& c = mesh.material.baseColor;
                        values = { c.r, c.g, c.b, c.a };
                    }
                    else if (auto it = mesh.material.parameters.find(field.name); it != mesh.material.parameters.end()
                        && it->second.size() == field.count)
                        std::copy(it->second.begin(), it->second.end(), values.begin());
                    const bool reset = InspectorFieldHeader(field.name.c_str(), "Inherit");
                    // Keep the edit across frames without reloading the material during a drag.
                    const auto id = ImGui::GetID("##value");
                    const int frame = ImGui::GetFrameCount();
                    if (m_materialDraftId == id && m_materialDraftFrame == frame - 1)
                        values = m_materialDraft;
                    ImGui::DragScalarN("##value", ImGuiDataType_Float, values.data(), field.count, 0.01f);
                    if (ImGui::IsItemActive())
                    {
                        m_materialDraft = values;
                        m_materialDraftId = id;
                        m_materialDraftFrame = frame;
                    }
                    const bool changed = ImGui::IsItemDeactivatedAfterEdit();
                    ImGui::PopID();
                    ImGui::PopID();
                    if (reset || changed)
                    {
                        edit([&](Json& doc) {
                            if (color)
                            {
                                if (reset) doc.erase("color");
                                else doc["color"] = values;
                            }
                            else if (reset)
                            {
                                if (doc.contains("parameters")) doc["parameters"].erase(field.name);
                            }
                            else doc["parameters"][field.name] = std::vector<float>(values.begin(), values.begin()+field.count);
                        });
                        return;
                    }
                }
                if (!layout.textureName.empty() && ImGui::BeginCombo(InspectorField(layout.textureName.c_str()).c_str(),
                    mesh.material.texturePath.empty() ? "<white>" : mesh.material.texturePath.c_str()))
                {
                    bool inherit = ImGui::Selectable("Inherit texture");
                    bool white = ImGui::Selectable("White texture");
                    fs::path selected;
                    for (const auto& asset : m_assetEntries)
                        if (HasExtension(asset, {".png", ".jpg", ".jpeg", ".bmp", ".tga"})
                            && ImGui::Selectable(ToAssetLabel(m_assetsRoot, asset).c_str())) selected = asset;
                    ImGui::EndCombo();
                    if (inherit || white || !selected.empty())
                        edit([&](Json& doc) {
                            if (inherit) doc.erase("texturePath");
                            else doc["texturePath"] = white ? "" : fs::relative(selected, file.parent_path()).generic_string();
                        });
                }
            }
        }
        catch (const std::exception& e) { m_materialEditorError = e.what(); }
        if (!m_materialEditorError.empty()) ImGui::TextWrapped("%s", m_materialEditorError.c_str());
    }

    void EditorState::SetMaterialResourcePath(MeshRendererComponent& mesh, const std::filesystem::path& path)
    {
        mesh.materialResourcePath = path.lexically_normal().string();
        mesh.materialResource.reset();
        mesh.materialResourceApplied = false;
        mesh.materialLoadFailedLogged = false;
        mesh.textureFromMesh = false;
        mesh.material.texturePath.clear();
        mesh.material.textureWidth = 0;
        mesh.material.textureHeight = 0;
        mesh.material.textureChannels = 0;
        mesh.material.texturePixels.reset();
        mesh.textureResource.reset();
        mesh.textureResourceApplied = false;
        mesh.textureLoadFailedLogged = false;
        mesh.shaderResource.reset();
        mesh.shaderResourceApplied = false;
        mesh.shaderLoadFailedLogged = false;
        mesh.meshResourceApplied = false;
        mesh.InvalidateDrawable();
    }

    void EditorState::SetEntityParent(World& world, EntityId entity, EntityId parent)
    {
        if (entity == kInvalidEntity || !world.IsAlive(entity) || entity == parent)
            return;
        if (parent != kInvalidEntity && (!world.IsAlive(parent) || IsDescendantOf(world, parent, entity)))
            return;

        HierarchyComponent* hierarchy = world.GetComponent<HierarchyComponent>(entity);
        if (!hierarchy)
            hierarchy = &world.AddComponent<HierarchyComponent>(entity);

        if (auto* oldParentHierarchy = world.GetComponent<HierarchyComponent>(hierarchy->parent))
        {
            auto& siblings = oldParentHierarchy->children;
            siblings.erase(std::remove(siblings.begin(), siblings.end(), entity), siblings.end());
        }

        hierarchy->parent = parent;
        if (parent == kInvalidEntity)
            return;

        HierarchyComponent* parentHierarchy = world.GetComponent<HierarchyComponent>(parent);
        if (!parentHierarchy)
            parentHierarchy = &world.AddComponent<HierarchyComponent>(parent);

        if (std::find(parentHierarchy->children.begin(), parentHierarchy->children.end(), entity) == parentHierarchy->children.end())
            parentHierarchy->children.push_back(entity);
    }

    void EditorState::RemoveHierarchyComponent(World& world, EntityId entity)
    {
        auto* hierarchy = world.GetComponent<HierarchyComponent>(entity);
        if (!hierarchy)
            return;

        if (auto* parentHierarchy = world.GetComponent<HierarchyComponent>(hierarchy->parent))
        {
            auto& siblings = parentHierarchy->children;
            siblings.erase(std::remove(siblings.begin(), siblings.end(), entity), siblings.end());
        }

        const std::vector<EntityId> children = hierarchy->children;
        for (EntityId child : children)
        {
            if (auto* childHierarchy = world.GetComponent<HierarchyComponent>(child))
                childHierarchy->parent = kInvalidEntity;
        }

        world.RemoveComponent<HierarchyComponent>(entity);
    }

    void EditorState::DestroyEntityWithChildren(World& world, EntityId entity)
    {
        if (entity == kInvalidEntity || !world.IsAlive(entity))
            return;

        std::vector<EntityId> children;
        if (auto* hierarchy = world.GetComponent<HierarchyComponent>(entity))
            children = hierarchy->children;

        for (EntityId child : children)
            DestroyEntityWithChildren(world, child);

        RemoveHierarchyComponent(world, entity);
        world.DestroyEntity(entity);
    }

    void EditorState::EnsureTransform(World& world, EntityId entity)
    {
        if (!world.HasComponent<TransformComponent>(entity))
            world.AddComponent<TransformComponent>(entity);
    }

    std::wstring EditorState::FindFallbackShaderPath(World& world) const
    {
        std::wstring shaderPath = L"Assets\\Shaders\\Color.hlsl";
        world.ForEach<MeshRendererComponent>(
            [&shaderPath](EntityId /*entity*/, MeshRendererComponent& mesh)
            {
                if (shaderPath == L"Assets\\Shaders\\Color.hlsl" && !mesh.material.shaderPath.empty())
                    shaderPath = mesh.material.shaderPath;
            });
        return shaderPath;
    }

    bool EditorState::IsDescendantOf(const World& world, EntityId entity, EntityId possibleAncestor) const
    {
        EntityId current = entity;
        for (int depth = 0; depth < 64; ++depth)
        {
            const auto* hierarchy = world.GetComponent<HierarchyComponent>(current);
            if (!hierarchy || hierarchy->parent == kInvalidEntity)
                return false;

            if (hierarchy->parent == possibleAncestor)
                return true;

            current = hierarchy->parent;
        }

        return true;
    }

    void EditorState::QueueDestroyEntity(EntityId entity)
    {
        if (entity != kInvalidEntity)
            m_pendingEntityDeletes.push_back(entity);
    }

    void EditorState::QueueRemoveMeshRenderer(EntityId entity)
    {
        if (entity != kInvalidEntity)
            m_pendingMeshRendererRemovals.push_back(entity);
    }

    void EditorState::ApplyPendingEditorOperations(World& world)
    {
        if (!m_pendingMeshRendererRemovals.empty())
        {
            for (EntityId entity : m_pendingMeshRendererRemovals)
            {
                if (world.IsAlive(entity))
                    world.RemoveComponent<MeshRendererComponent>(entity);
            }
            m_pendingMeshRendererRemovals.clear();
        }

        if (!m_pendingEntityDeletes.empty())
        {
            for (EntityId entity : m_pendingEntityDeletes)
                DestroyEntityWithChildren(world, entity);
            m_pendingEntityDeletes.clear();

            if (m_selectedEntity == kInvalidEntity || !world.IsAlive(m_selectedEntity))
                SelectFirstEntity(world);
        }
    }

    void EditorState::DrawAudio(World& world)
    {
        ImGui::SetNextWindowSize({410, 540}, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Audio", &m_showAudio)) { ImGui::End(); return; }
        auto& audio = m_gameplayState->Audio();
        const auto stats = audio.GetStats();
        ImGui::Text("Voices %u / %u    Pending %u    Blocked %u", stats.active, AudioSystem::VoiceLimit,
            stats.pending, stats.occluded);
        ImGui::Text("Requests %u    Rejected %u    Stolen %u", stats.requests, stats.rejected, stats.stolen);
        ImGui::Text("Streams %u    Jobs %u    PCM %.1f KiB", stats.streams, stats.jobs, stats.pcmBytes / 1024.0);
        ImGui::Text("Buffered %.0f ms    Underruns %u", stats.bufferedMs, stats.underruns);
        ImGui::Text("Max decode %.2f ms    Errors %u", stats.maxDecodeMs, stats.errors);
        if (stats.deviceFailed) ImGui::TextWrapped("Audio unavailable. See Console, then retry Play.");
        ImGui::SeparatorText("Mixer");
        for (auto bus : { AudioBus::Music, AudioBus::SFX })
        {
            float gain = audio.BusVolume(bus);
            if (ImGui::SliderFloat(bus == AudioBus::Music ? "Music" : "SFX", &gain, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp))
                audio.SetBusVolume(bus, gain);
        }
        ImGui::Text("Music duck gain %.2f", stats.duckGain);
        bool changed = ImGui::Checkbox("Echo", &m_audioEcho);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Compressor", &m_audioCompressor);
        if (changed) audio.SetEffects(m_audioEcho, m_audioCompressor);
        if (!m_simulationEnabled) ImGui::TextDisabled("Enter Play to control sources");
        else
        {
            ImGui::SeparatorText("Scene");
            for (auto id : world.GetEntities())
            {
                auto* source = world.GetComponent<AudioSourceComponent>(id);
                auto* t = world.GetComponent<TransformComponent>(id);
                auto* c = world.GetComponent<ColliderComponent>(id);
                auto* body = world.GetComponent<RigidbodyComponent>(id);
                const bool wall = c && !c->isTrigger && c->type == ColliderType::Box && (!body || body->isStatic);
                const bool listener = world.HasComponent<AudioListenerComponent>(id);
                if (!t || (!source && !listener && !wall)) continue;
                ImGui::PushID(int(id));
                const auto* tag = world.GetComponent<TagComponent>(id);
                ImGui::Text("%s [%u]", tag ? tag->name.c_str() : "Entity", id);
                if (listener || wall || (source && source->spatial))
                    ImGui::SliderFloat("Position X", &t->x, -10, 10);
                if (source)
                {
                    if (ImGui::SmallButton("Restart")) audio.Play(id);
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Stop")) audio.StopSource(id);
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Delete entity")) QueueDestroyEntity(id);
                    if (!source->stream && !source->loop && source->bus == AudioBus::SFX)
                    {
                        if (ImGui::SmallButton("Stress: 64 + priority"))
                        {
                            AudioPlayParams p = *source;
                            p.priority = 0;
                            p.duck = false;
                            p.volume = 0.008f;
                            for (int i = 0; i < 64; ++i) audio.PlayOneShot(p, t->position);
                            audio.Play(id);
                        }
                    }
                }
                ImGui::PopID();
            }
        }
        ImGui::End();
    }

    void EditorState::UpdateStatistics(float dt)
    {
        m_lastFrameTimeMs = dt * 1000.0f;
        m_statsTimer += dt;
        ++m_statsFrameCount;

        if (m_statsTimer >= 1.0f)
        {
            m_averageFps = m_statsFrameCount / m_statsTimer;
            m_statsTimer = 0.0f;
            m_statsFrameCount = 0;
        }
    }

    void EditorState::DrawAssets()
    {
        if (!ImGui::Begin("Assets"))
        {
            ImGui::End();
            return;
        }

        if (ImGui::RadioButton("Tree", !m_assetGrid)) m_assetGrid = false;
        ImGui::SameLine();
        if (ImGui::RadioButton("Explorer", m_assetGrid)) m_assetGrid = true;
        ImGui::SameLine();
        if (ImGui::Button("Rescan Assets"))
        {
            RefreshAssets();
            m_assetError.clear();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", m_assetsRoot.string().c_str());

        if (!m_assetDirectories.contains(m_assetsRoot))
        {
            ImGui::TextDisabled("Assets folder is unavailable");
            ImGui::End();
            return;
        }
        if (!m_assetError.empty())
        {
            if (ImGui::SmallButton("Dismiss")) m_assetError.clear();
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{ 1.0f, 0.53f, 0.43f, 1.0f });
            ImGui::TextWrapped("%s", m_assetError.c_str());
            ImGui::PopStyleColor();
        }

        if (m_assetGrid)
        {
            if (!m_assetDirectories.contains(m_assetFolder)) m_assetFolder = m_assetsRoot;
            ImGui::BeginDisabled(m_assetFolder == m_assetsRoot);
            if (ImGui::SmallButton("Up")) m_assetFolder = m_assetFolder.parent_path();
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::SmallButton("Assets")) m_assetFolder = m_assetsRoot;
            auto current = m_assetsRoot;
            for (const auto& part : m_assetFolder.lexically_relative(m_assetsRoot))
            {
                if (part == ".") break;
                current /= part;
                ImGui::SameLine();
                ImGui::TextDisabled(">");
                ImGui::SameLine();
                ImGui::PushID(current.string().c_str());
                if (ImGui::SmallButton(part.string().c_str())) m_assetFolder = current;
                ImGui::PopID();
            }
            ImGui::Separator();
            DrawAssetGrid();
        }
        else
        {
            ImGui::Separator();
            ImGui::BeginChild("AssetBrowser", ImVec2(0, 0), 0, ImGuiWindowFlags_HorizontalScrollbar);
            const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV
                | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp;
            if (ImGui::BeginTable("AssetBrowserTable", 2, flags))
            {
                ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.72f);
                ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 0.28f);
                ImGui::TableHeadersRow();
                DrawAssetDirectory(m_assetsRoot);
                ImGui::EndTable();
            }
            ImGui::EndChild();
        }
        ImGui::End();
    }

    void EditorState::DrawAssetDirectory(const std::filesystem::path& directory)
    {
        const auto& entries = m_assetDirectories.at(directory);
        for (const auto& path : entries.folders)
        {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::PushID(path.string().c_str());
            const bool open = ImGui::TreeNodeEx(
                path.filename().string().c_str(),
                ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanFullWidth);
            ImGui::TableSetColumnIndex(1);
            ImGui::TextDisabled("Folder");
            if (open)
            {
                DrawAssetDirectory(path);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        for (const auto& path : entries.files)
        {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::PushStyleColor(ImGuiCol_Text, AssetTypeColor(path));
            ImGui::Selectable(path.filename().string().c_str(), path == m_selectedAsset, ImGuiSelectableFlags_SpanAllColumns);
            ImGui::PopStyleColor();
            HandleAssetItem(path);
            ImGui::TableSetColumnIndex(1);
            ImGui::TextDisabled("%s", AssetTypeLabel(path));
        }
    }

    void EditorState::DrawAssetGrid()
    {
        ImGui::PushID(m_assetFolder.string().c_str());
        if (ImGui::BeginChild("Grid"))
        {
            const auto& entries = m_assetDirectories.at(m_assetFolder);
            const int folders = static_cast<int>(entries.folders.size());
            const int count = folders + static_cast<int>(entries.files.size());
            if (!count) ImGui::TextDisabled("This folder is empty");
            const auto spacing = ImGui::GetStyle().ItemSpacing;
            const float available = ImGui::GetContentRegionAvail().x;
            const int columns = (std::max)(1, static_cast<int>((available + spacing.x) / (124 + spacing.x)));
            const float width = std::floor((available + spacing.x) / columns - spacing.x);
            const float height = 55.0f + 2.0f * ImGui::GetTextLineHeight();
            ImGuiListClipper rows;
            rows.Begin((count + columns - 1) / columns, height + spacing.y);
            while (rows.Step())
            {
                for (int i = rows.DisplayStart * columns; i < (std::min)(count, rows.DisplayEnd * columns); ++i)
                {
                    if (i % columns) ImGui::SameLine();
                    const bool folder = i < folders;
                    const auto& path = folder ? entries.folders[i] : entries.files[i - folders];
                    ImGui::PushID(path.string().c_str());
                    const auto pos = ImGui::GetCursorScreenPos();
                    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4{ 0.13f, 0.30f, 0.52f, 1.0f });
                    ImGui::Selectable("##tile", path == m_selectedAsset, 0, ImVec2(width, height));
                    ImGui::PopStyleColor();
                    DrawAssetTile(path, folder, pos, width);
                    if (folder)
                    {
                        if (ImGui::IsItemClicked())
                        {
                            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) m_assetFolder = path;
                            m_selectedAsset = path;
                        }
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.string().c_str());
                    }
                    else HandleAssetItem(path);
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopID();
    }

    void EditorState::HandleAssetItem(const std::filesystem::path& path)
    {
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m_selectedAsset = path;
        if (ImGui::IsItemClicked())
        {
            m_selectedAsset = path;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            {
                m_assetError.clear();
                if (IsPrefabAssetPath(path)) OpenPrefab(path, false);
                else if (IsSceneAssetPath(path)) QueueSceneLoad(path);
                else OpenAssetFile(path);
            }
        }

        if (ImGui::BeginPopupContextItem())
        {
            if (IsPrefabAssetPath(path))
            {
                const bool canAdd = !m_simulationEnabled && m_gameplayState->HasScene()
                    && !m_gameplayState->IsSceneLoading() && !m_playSnapshot.document;
                if (ImGui::MenuItem("Add to Scene", nullptr, false, canAdd))
                    OpenPrefab(path, true);
            }
            if (ImGui::MenuItem("Open File")) OpenAssetFile(path);
            ImGui::EndPopup();
        }
        else if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.string().c_str());
    }

    void EditorState::DrawStatistics(World& world)
    {
        UWU_PROFILE_ZONE("Editor statistics");
        if (!ImGui::Begin("Statistics"))
        {
            ImGui::End();
            return;
        }
        ImGui::Text("FPS: %.1f", m_averageFps);
        ImGui::Text("Frame time: %.3f ms", m_lastFrameTimeMs);
        ImGui::Separator();
        ImGui::Text("Entities: %zu", world.EntityCount());
        ImGui::Text("Mesh renderers: %zu", world.ComponentCount<MeshRendererComponent>());
        ImGui::Text("Rigidbodies: %zu", world.ComponentCount<RigidbodyComponent>());
        ImGui::Text("Colliders: %zu", world.ComponentCount<ColliderComponent>());
        ImGui::Text("Cameras: %zu", world.ComponentCount<CameraComponent>());
        ImGui::Text("Active physics contacts: %zu",
            m_gameplayState ? m_gameplayState->GetPhysicsContactCount() : 0);
        ImGui::End();
    }

    void EditorState::DrawConsole()
    {
        if (!ImGui::Begin("Console"))
        {
            ImGui::End();
            return;
        }

        ImGui::Checkbox("Trace", &m_showTraceLogs);
        ImGui::SameLine();
        ImGui::Checkbox("Info", &m_showInfoLogs);
        ImGui::SameLine();
        ImGui::Checkbox("Warn", &m_showWarnLogs);
        ImGui::SameLine();
        ImGui::Checkbox("Error", &m_showErrorLogs);
        ImGui::SameLine();
        ImGui::Checkbox("Events", &m_showEventLogs);

        ImGui::Separator();
        ImGui::BeginChild("ConsoleScroll", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar);

        const auto entries = Logger::GetEntries();
        for (const Logger::Entry& entry : entries)
        {
            bool visible = false;
            ImVec4 color{ 0.85f, 0.85f, 0.85f, 1.0f };
            switch (entry.level)
            {
            case Logger::Level::Trace:
                visible = m_showTraceLogs;
                color = ImVec4(0.60f, 0.62f, 0.66f, 1.0f);
                break;
            case Logger::Level::Info:
                visible = m_showInfoLogs;
                color = ImVec4(0.78f, 0.86f, 1.00f, 1.0f);
                break;
            case Logger::Level::Warn:
                visible = m_showWarnLogs;
                color = ImVec4(1.00f, 0.78f, 0.30f, 1.0f);
                break;
            case Logger::Level::Error:
                visible = m_showErrorLogs;
                color = ImVec4(1.00f, 0.35f, 0.32f, 1.0f);
                break;
            case Logger::Level::Event:
                visible = m_showEventLogs;
                color = ImVec4(0.48f, 0.82f, 0.68f, 1.0f);
                break;
            }

            if (!visible)
                continue;

            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(entry.formattedLine.c_str());
            ImGui::PopStyleColor();
        }

        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
            ImGui::SetScrollHereY(1.0f);

        ImGui::EndChild();
        ImGui::End();
    }

    void EditorState::RefreshAssets()
    {
        m_assetEntries.clear();
        m_assetDirectories.clear();
        if (m_assetsRoot.empty() || !std::filesystem::exists(m_assetsRoot))
            return;

        try
        {
            m_assetDirectories.try_emplace(m_assetsRoot);
            for (const auto& entry : std::filesystem::recursive_directory_iterator(m_assetsRoot))
            {
                const auto path = entry.path().lexically_normal();
                if (entry.is_directory())
                {
                    m_assetDirectories[path.parent_path()].folders.push_back(path);
                    m_assetDirectories.try_emplace(path);
                }
                else if (entry.is_regular_file())
                {
                    m_assetDirectories[path.parent_path()].files.push_back(path);
                    m_assetEntries.push_back(path);
                }
            }
            std::sort(m_assetEntries.begin(), m_assetEntries.end());
            for (auto& [path, directory] : m_assetDirectories)
            {
                std::sort(directory.folders.begin(), directory.folders.end());
                std::sort(directory.files.begin(), directory.files.end());
            }
        }
        catch (const std::exception& e)
        {
            UWU_ENGINE_WARN("[Editor] Asset refresh failed: {}", e.what());
        }
    }

    void EditorState::QueueSceneLoad(const std::filesystem::path& path)
    {
        if (!m_gameplayState)
            return;

        // Keep Play and its snapshot until the replacement world has been validated.
        m_gameplayState->RequestSceneLoad(path.lexically_normal().string());
    }

    void EditorState::ApplyPendingSceneLoad()
    {
        const auto applied = m_gameplayState->ApplyPendingSceneLoad(true);
        if (applied.value_or(false) && !m_gameplayState->m_scriptPlay)
            m_simulationEnabled = false;
        if (!m_simulationEnabled && m_playSnapshot.document)
        {
            if (!applied.value_or(false) && m_gameplayState->ApplyScene(m_playSnapshot, true))
                SelectFirstEntity(m_gameplayState->GetWorld());
            m_playSnapshot = {};
        }
        if (applied.value_or(false))
        {
            SelectFirstEntity(m_gameplayState->GetWorld());
        }
    }

    void EditorState::OpenAssetFile(const std::filesystem::path& path) const
    {
#if defined(_WIN32)
        const std::wstring widePath = path.wstring();
        HINSTANCE result = ShellExecuteW(nullptr, L"open", widePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<intptr_t>(result) <= 32)
            UWU_ENGINE_WARN("[Editor] Failed to open asset '{}'", path.string());
#else
        UWU_ENGINE_WARN("[Editor] Opening assets is not implemented on this platform: '{}'", path.string());
#endif
    }

    void EditorState::SelectFirstEntity(World& world)
    {
        const std::vector<EntityId> entities = world.GetEntities();
        m_selectedEntity = entities.empty() ? kInvalidEntity : entities.front();
    }

}
