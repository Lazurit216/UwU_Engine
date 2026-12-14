#include "uwupch.h"
#include "GamePauseState.h"

#include <imgui.h>

namespace UwU_Engine
{
    void GamePauseState::OnEnter(const StateContext& ctx)
    {
        m_shouldPop = false;
        UWU_ENGINE_INFO("[GamePause] Entered");
    }

    void GamePauseState::OnExit(const StateContext& ctx)
    {
        UWU_ENGINE_INFO("[GamePause] Exited");
    }

    bool GamePauseState::OnEvent(const StateContext& ctx, Event& e)
    {
        if (e.GetType() == EventType::KeyPressed)
        {
            if (static_cast<KeyPressedEvent&>(e).GetKeyCode() == VK_ESCAPE)
                m_shouldPop = true;
            e.Handled = true;
        }
        else if (e.GetType() == EventType::KeyReleased)
            e.Handled = true;
        return e.Handled;
    }

    StateTransition GamePauseState::Update(const StateContext& ctx, float dt)
    {
        if (m_shouldPop)
            return StateTransition::Pop();

        return StateTransition::None();
    }

    void GamePauseState::Render(const StateContext& ctx)
    {
        if (!ImGui::GetCurrentContext()) return;
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        if (ImGui::Begin("Paused", nullptr, ImGuiWindowFlags_AlwaysAutoResize
            | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse))
        {
            if (ImGui::Button("Resume (Esc)")) m_shouldPop = true;
        }
        ImGui::End();
    }
}