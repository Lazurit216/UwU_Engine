#pragma once
#include "Engine/Core.h"
#include "Engine/Window.h"

namespace UwU_Engine
{
    class UWU_API Win32Window final : public Window {
    public:
        Win32Window();
        ~Win32Window() override;

        bool Init(const WindowProps& props) override;

        void Show() override;
        void Hide() override;
        void Close() override;
        void PollEvents() override;
        void SwapBuffers() override; 

        bool ShouldClose() const override { return m_shouldClose; }
        int GetWidth() const override { return m_width; }
        int GetHeight() const override { return m_height; }
        std::string GetTitle()       const override { return m_title; }
        std::string GetOriginalTitle()       const override { return m_originalTitle; }

        void* GetNativeHandle() const override { return (void*)m_hwnd; }

        void SetTitle(const std::string& title) override;

        void Focus() override;
        bool IsFocused() const override;

        void Minimize() override;
        void Maximize() override;
        void Restore() override;
    private:
        static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

        bool RegisterWindowClass();
        HWND CreateWindowHandle(int width, int height, const std::wstring& title, bool fullscreen);
    private:
        HWND m_hwnd = nullptr;
        bool m_middleDown = false;
        HINSTANCE m_hInstance = nullptr;
        HICON m_captionIcon = nullptr;
        HICON m_taskbarIcon = nullptr;
        std::wstring m_windowClassName; 
    };
}
