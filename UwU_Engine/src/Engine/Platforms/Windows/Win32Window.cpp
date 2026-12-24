#include "uwupch.h"
#include "Win32Window.h"
#include "WindowIconResources.h"

#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <shellapi.h>
#include <wrl/client.h>
#include "Engine/Events/WindowEvents.h"
#include "Engine/Events/KeyboardEvents.h"
#include "Engine/Events/MouseEvents.h"  

#include "imgui.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace UwU_Engine
{
    static std::wstring ToWide(const std::string& s)
    {
        if (s.empty()) return {};
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
        std::wstring r(n, 0);
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, r.data(), n);
        return r;
    }

    static HICON LoadWindowIcon(HINSTANCE module, int resource, int widthMetric, int heightMetric)
    {
        return static_cast<HICON>(LoadImageW(module, MAKEINTRESOURCEW(resource), IMAGE_ICON,
            GetSystemMetrics(widthMetric), GetSystemMetrics(heightMetric), 0));
    }

    static std::wstring GetExecutablePath()
    {
        std::wstring path(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
            if (!length) return {};
            if (length < path.size())
            {
                path.resize(length);
                return path;
            }
            path.resize(path.size() * 2);
        }
    }

    static HRESULT SetTaskbarProperties(HWND window, const std::wstring& executable)
    {
        const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE)
            return apartment;

        HRESULT result;
        {
            Microsoft::WRL::ComPtr<IPropertyStore> store;
            result = SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(store.GetAddressOf()));
            if (SUCCEEDED(result))
            {
                // Publish the AppUserModelID after setting the relaunch properties.
                const bool clear = executable.empty();
                const std::pair<PROPERTYKEY, std::wstring> properties[] = {
                    { PKEY_AppUserModel_RelaunchCommand, L"\"" + executable + L"\"" },
                    { PKEY_AppUserModel_RelaunchDisplayNameResource, L"UwU Engine" },
                    { PKEY_AppUserModel_RelaunchIconResource,
                        executable + L",-" + std::to_wstring(UWU_ICON_TASKBAR) },
                    { PKEY_AppUserModel_ID, L"UwUEngine.Sandbox" },
                };
                for (const auto& [key, text] : properties)
                {
                    PROPVARIANT value{};
                    const HRESULT initialized = clear ? S_OK : InitPropVariantFromString(text.c_str(), &value);
                    const HRESULT updated = SUCCEEDED(initialized) ? store->SetValue(key, value) : initialized;
                    PropVariantClear(&value);
                    if (FAILED(updated))
                    {
                        result = updated;
                        if (!clear) break;
                    }
                }
            }
        }
        if (SUCCEEDED(apartment)) CoUninitialize();
        return result;
    }

    Win32Window::Win32Window()
    {
        m_hInstance = GetModuleHandleW(nullptr);
        static int s_count = 0;
        m_windowClassName = L"UwUWindow_" + std::to_wstring(++s_count);
    }

    Win32Window::~Win32Window()
    {
        if (m_hwnd) { DestroyWindow(m_hwnd); m_hwnd = nullptr; }
        UnregisterClassW(m_windowClassName.c_str(), m_hInstance);
        if (m_captionIcon) DestroyIcon(m_captionIcon);
        if (m_taskbarIcon) DestroyIcon(m_taskbarIcon);
    }

    bool Win32Window::Init(const WindowProps& props)
    {
        m_originalTitle = props.title;
        m_title = m_originalTitle;

        m_width = props.width;
        m_height = props.height;

        if (!RegisterWindowClass()) return false;
        m_hwnd = CreateWindowHandle(props.width, props.height,
            ToWide(props.title), props.fullscreen);
        if (!m_hwnd)
        {
            UWU_ENGINE_ERROR("[Win32Window] CreateWindowHandle failed: {}", GetLastError());
            return false;
        }
        if (m_taskbarIcon)
        {
            const auto executable = GetExecutablePath();
            if (executable.empty() || FAILED(SetTaskbarProperties(m_hwnd, executable)))
                UWU_ENGINE_WARN("[Win32Window] Could not configure the taskbar icon");
        }
        // Foreground only. Keep the normal cursor and WM_MOUSEMOVE for editor controls.
        const RAWINPUTDEVICE mouse{ 0x01, 0x02, 0, nullptr };
        if (!RegisterRawInputDevices(&mouse, 1, sizeof(mouse)))
            UWU_ENGINE_WARN("[Win32Window] Relative mouse unavailable: {}", GetLastError());
        UWU_ENGINE_INFO("[Win32Window] '{}' {}x{} created", m_title, m_width, m_height);
        return true;
    }

    bool Win32Window::RegisterWindowClass()
    {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = m_hInstance;
        wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
        m_captionIcon = LoadWindowIcon(m_hInstance, UWU_ICON_CAPTION, SM_CXSMICON, SM_CYSMICON);
        m_taskbarIcon = LoadWindowIcon(m_hInstance, UWU_ICON_TASKBAR, SM_CXICON, SM_CYICON);
        wc.hIcon = m_taskbarIcon ? m_taskbarIcon : LoadIconA(nullptr, IDI_APPLICATION);
        wc.hIconSm = m_captionIcon;
        wc.lpszClassName = m_windowClassName.c_str();

        if (!RegisterClassExW(&wc))
        {
            UWU_ENGINE_ERROR("[Win32Window] RegisterClassEx failed: {}", GetLastError());
            return false;
        }
        return true;
    }

    HWND Win32Window::CreateWindowHandle(int w, int h,
        const std::wstring& title, bool fullscreen)
    {
        DWORD style = fullscreen ? WS_POPUP : WS_OVERLAPPEDWINDOW;
        DWORD exStyle = fullscreen ? WS_EX_TOPMOST : 0;

        if (fullscreen)
        {
            w = GetSystemMetrics(SM_CXSCREEN);
            h = GetSystemMetrics(SM_CYSCREEN);
        }

        RECT rect{ 0, 0, w, h };
        AdjustWindowRectEx(&rect, style, FALSE, exStyle);

        int x = (GetSystemMetrics(SM_CXSCREEN) - (rect.right - rect.left)) / 2;
        int y = (GetSystemMetrics(SM_CYSCREEN) - (rect.bottom - rect.top)) / 2;

        return CreateWindowExW(
            exStyle, m_windowClassName.c_str(), title.c_str(), style,
            x, y, rect.right - rect.left, rect.bottom - rect.top,
            nullptr, nullptr, m_hInstance,
            this);  // passed to WM_NCCREATE via lpCreateParams
    }

    void Win32Window::Show() { if (m_hwnd) { ShowWindow(m_hwnd, SW_SHOW); UpdateWindow(m_hwnd); } }
    void Win32Window::Hide() { if (m_hwnd) ShowWindow(m_hwnd, SW_HIDE); }
    void Win32Window::Minimize() { if (m_hwnd) ShowWindow(m_hwnd, SW_MINIMIZE); }
    void Win32Window::Maximize() { if (m_hwnd) ShowWindow(m_hwnd, SW_MAXIMIZE); }
    void Win32Window::Restore() { if (m_hwnd) ShowWindow(m_hwnd, SW_RESTORE); }
    void Win32Window::Focus() { if (m_hwnd) SetForegroundWindow(m_hwnd); }
    bool Win32Window::IsFocused() const { return m_hwnd && GetForegroundWindow() == m_hwnd; }

    void Win32Window::Close()
    {
        m_shouldClose = true;
        if (m_hwnd) { DestroyWindow(m_hwnd); m_hwnd = nullptr; }
    }

    void Win32Window::PollEvents()
    {
        MSG msg;
        while (PeekMessageW(&msg, m_hwnd, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    void Win32Window::SwapBuffers()
    {

    }
    void Win32Window::SetTitle(const std::string& title)
    {
        m_title = title;
        if (m_hwnd) SetWindowTextW(m_hwnd, ToWide(title).c_str());
    }

    LRESULT CALLBACK Win32Window::WndProc(HWND hwnd, UINT msg,
        WPARAM wParam, LPARAM lParam)
    {
        if (msg == WM_NCCREATE)
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        auto* self = reinterpret_cast<Win32Window*>(
            GetWindowLongPtrW(hwnd, GWLP_USERDATA));

        if (self && msg == WM_NCDESTROY && self->m_taskbarIcon)
            SetTaskbarProperties(hwnd, {});

        if (!self || !self->m_eventCallback)
            return DefWindowProcW(hwnd, msg, wParam, lParam);

        if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam))
            return 0;

        switch (msg)
        {
        case WM_CLOSE:
        {
            self->m_shouldClose = true;
            WindowCloseEvent e;
            self->m_eventCallback(e);
            DestroyWindow(hwnd);
            return 0;
        }

        case WM_DESTROY:
            self->m_hwnd = nullptr;
            // Do NOT PostQuitMessage - Application controls the loop exit.
            return 0;

        case WM_SIZE:
        {
            int w = LOWORD(lParam);
            int h = HIWORD(lParam);
            self->m_width = w;
            self->m_height = h;

            switch (wParam)
            {
            case SIZE_MINIMIZED:
            {
                WindowMinimizeEvent e;
                self->m_eventCallback(e);
                break;
            }
            case SIZE_MAXIMIZED:
            {
                WindowMaximizeEvent me;
                self->m_eventCallback(me);
                if (w > 0 && h > 0)
                {
                    WindowResizeEvent re(w, h);
                    self->m_eventCallback(re);
                }
                break;
            }
            case SIZE_RESTORED:
            {
                WindowRestoreEvent re;
                self->m_eventCallback(re);
                if (w > 0 && h > 0)
                {
                    WindowResizeEvent rse(w, h);
                    self->m_eventCallback(rse);
                }
                break;
            }
            }
            return 0;
        }

        case WM_KEYDOWN:
        {
            // Repeated WM_KEYDOWN messages must not retrigger toggle actions.
            if (lParam & (1LL << 30)) return 0;
            KeyPressedEvent e(static_cast<int>(wParam));
            self->m_eventCallback(e);
            return 0;
        }

        case WM_KEYUP:
        {
            KeyReleasedEvent e(static_cast<int>(wParam));
            self->m_eventCallback(e);
            return 0;
        }

        case WM_LBUTTONDOWN:
        {
            SetCapture(hwnd);  // track mouse even when dragged outside window
            MouseButtonPressedEvent e(MouseButton::Left,
                static_cast<float>(LOWORD(lParam)), static_cast<float>(HIWORD(lParam)));
            self->m_eventCallback(e); return 0;
        }
        case WM_LBUTTONUP:
        {
            ReleaseCapture();
            MouseButtonReleasedEvent e(MouseButton::Left,
                static_cast<float>(LOWORD(lParam)), static_cast<float>(HIWORD(lParam)));
            self->m_eventCallback(e); return 0;
        }
        case WM_RBUTTONDOWN:
        {
            SetCapture(hwnd);
            MouseButtonPressedEvent e(MouseButton::Right,
                static_cast<float>(LOWORD(lParam)), static_cast<float>(HIWORD(lParam)));
            self->m_eventCallback(e); return 0;
        }
        case WM_RBUTTONUP:
        {
            ReleaseCapture();
            MouseButtonReleasedEvent e(MouseButton::Right,
                static_cast<float>(LOWORD(lParam)), static_cast<float>(HIWORD(lParam)));
            self->m_eventCallback(e); return 0;
        }

        case WM_MBUTTONDOWN:
        {
            SetCapture(hwnd);
            self->m_middleDown = true;
            MouseButtonPressedEvent e(MouseButton::Middle,
                static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            self->m_eventCallback(e); return 0;
        }
        case WM_MBUTTONUP:
        case WM_CAPTURECHANGED:
        {
            if (!self->m_middleDown) break;
            self->m_middleDown = false;
            if (msg == WM_MBUTTONUP && GetCapture() == hwnd && !(wParam & (MK_LBUTTON | MK_RBUTTON)))
                ReleaseCapture();
            MouseButtonReleasedEvent e(MouseButton::Middle,
                static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            self->m_eventCallback(e); return 0;
        }
        case WM_KILLFOCUS:
        {
            WindowFocusLostEvent e;
            self->m_eventCallback(e);
            break;
        }
        case WM_INPUT:
        {
            RAWINPUT raw{};
            UINT size = sizeof(raw);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &raw, &size,
                    sizeof(RAWINPUTHEADER)) != UINT(-1) && raw.header.dwType == RIM_TYPEMOUSE)
            {
                const auto& mouse = raw.data.mouse;
                if (!(mouse.usFlags & MOUSE_MOVE_ABSOLUTE) && (mouse.lLastX || mouse.lLastY))
                {
                    MouseMotionEvent e(static_cast<float>(mouse.lLastX), static_cast<float>(mouse.lLastY));
                    self->m_eventCallback(e);
                }
            }
            break; // DefWindowProc must clean up foreground raw input.
        }
        case WM_MOUSEMOVE:
        {
            MouseMovedEvent e(static_cast<short>(LOWORD(lParam)),
                static_cast<short>(HIWORD(lParam)));
            self->m_eventCallback(e); return 0;
        }

        case WM_MOUSEWHEEL:
        {
            POINT pt{
                static_cast<short>(LOWORD(lParam)),
                static_cast<short>(HIWORD(lParam))
            };
            ScreenToClient(hwnd, &pt);

            const float delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam))
                / static_cast<float>(WHEEL_DELTA);
            MouseWheelEvent e(delta, static_cast<float>(pt.x), static_cast<float>(pt.y));
            self->m_eventCallback(e);
            return 0;
        }

        }

        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}
