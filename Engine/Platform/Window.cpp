#include "Engine/Platform/Window.h"
#include "Engine/Platform/Input.h"
#include "Engine/Core/Log/Log.h"

extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace df::platform
{
	static std::wstring utf8ToWide(std::string_view utf8Str)
	{
		if (utf8Str.empty())
		{
			return L"";
		}
		int sizeNeeded = MultiByteToWideChar(CP_UTF8, 0, utf8Str.data(), static_cast<int>(utf8Str.size()), nullptr, 0);
		std::wstring result(sizeNeeded, 0);
		MultiByteToWideChar(CP_UTF8, 0, utf8Str.data(), static_cast<int>(utf8Str.size()), result.data(), sizeNeeded);
		return result;
	}

	Window::Window()
		: m_hinstance(GetModuleHandleW(nullptr))
	{
	}

	Window::~Window()
	{
		shutdown();
	}

	bool Window::init(const WindowDesc& desc)
	{
		// Enable PerMonitorV2 DPI awareness
		SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

		m_width = desc.width;
		m_height = desc.height;

		const wchar_t* className = L"DarkFireWindowClass";

		WNDCLASSEXW wc{};
		wc.cbSize = sizeof(WNDCLASSEXW);
		wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
		wc.lpfnWndProc = staticWndProc;
		wc.hInstance = m_hinstance;
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
		wc.lpszClassName = className;

		RegisterClassExW(&wc);

		DWORD style = WS_OVERLAPPEDWINDOW;
		if (!desc.resizable)
		{
			style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
		}

		RECT wr{0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height)};
		AdjustWindowRect(&wr, style, FALSE);

		int winX = CW_USEDEFAULT;
		int winY = CW_USEDEFAULT;
		int winW = wr.right - wr.left;
		int winH = wr.bottom - wr.top;
		const int screenW = GetSystemMetrics(SM_CXSCREEN);
		const int screenH = GetSystemMetrics(SM_CYSCREEN);
		if (desc.fullscreen || (screenH > 0 && winH > screenH) ||
			(screenW > 0 && static_cast<int>(m_width) >= screenW && static_cast<int>(m_height) >= screenH))
		{
			style = WS_POPUP;
			winX = 0;
			winY = 0;
			winW = static_cast<int>(m_width);
			winH = static_cast<int>(m_height);
		}

		std::wstring wideTitle = utf8ToWide(desc.title);

		m_hwnd = CreateWindowExW(0, className, wideTitle.c_str(), style, winX, winY, winW, winH, nullptr, nullptr,
			m_hinstance, this);

		if (!m_hwnd)
		{
			df::Log::get().fatal("Platform", "Failed to create Win32 window!");
			return false;
		}

		SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));

		const UINT dpi = GetDpiForWindow(m_hwnd);
		m_dpiScale = (dpi > 0) ? static_cast<float>(dpi) / 96.0f : 1.0f;

		ShowWindow(m_hwnd, SW_SHOW);
		UpdateWindow(m_hwnd);

		m_isFocused = true;
		Input::init();

		df::Log::get().info("Platform", "Window '{}' created ({}, {}) [DPI scale: {:.2f}]", desc.title, m_width,
			m_height, m_dpiScale);
		return true;
	}

	void Window::shutdown()
	{
		if (m_hwnd)
		{
			DestroyWindow(m_hwnd);
			m_hwnd = nullptr;
		}
	}

	void Window::pollEvents()
	{
		MSG msg;
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
		{
			if (msg.message == WM_QUIT)
			{
				m_shouldClose = true;
			}
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
	}

	void Window::setTitle(const std::string& title)
	{
		if (m_hwnd)
		{
			std::wstring wideTitle = utf8ToWide(title);
			SetWindowTextW(m_hwnd, wideTitle.c_str());
		}
	}

	LRESULT CALLBACK Window::staticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		Window* window = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if (!window && msg == WM_CREATE)
		{
			CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
			window = reinterpret_cast<Window*>(cs->lpCreateParams);
			SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
		}

		if (window)
		{
			return window->handleMessage(hwnd, msg, wParam, lParam);
		}

		return DefWindowProcW(hwnd, msg, wParam, lParam);
	}

	KeyCode Window::translateKeyMessage(WPARAM wParam, LPARAM lParam) noexcept
	{
		const uint32_t scanCode = static_cast<uint32_t>((lParam >> 16) & 0xFF);
		const bool extended = ((lParam >> 24) & 0x1) != 0;
		switch (wParam)
		{
			case VK_SHIFT:
				return (scanCode == 0x36) ? KeyCode::RightShift : KeyCode::LeftShift; // 0x36: right shift scancode
			case VK_CONTROL:
				return extended ? KeyCode::RightControl : KeyCode::LeftControl;
			case VK_MENU:
				return extended ? KeyCode::RightAlt : KeyCode::LeftAlt;
			default:
				return static_cast<KeyCode>(wParam);
		}
	}

	bool Window::dispatchKeyMessage(UINT msg, WPARAM wParam, LPARAM lParam) noexcept
	{
		switch (msg)
		{
			case WM_KEYDOWN:
			case WM_SYSKEYDOWN:
				Input::onKeyDown(translateKeyMessage(wParam, lParam));
				return true;
			case WM_KEYUP:
			case WM_SYSKEYUP:
				Input::onKeyUp(translateKeyMessage(wParam, lParam));
				return true;
			default:
				return false;
		}
	}

	LRESULT Window::handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam))
		{
			return 1;
		}

		switch (msg)
		{
			case WM_DPICHANGED:
			{
				m_dpiScale = static_cast<float>(LOWORD(wParam)) / 96.0f;
				auto* prcNewWindow = reinterpret_cast<RECT*>(lParam);
				SetWindowPos(hwnd, nullptr, prcNewWindow->left, prcNewWindow->top,
					prcNewWindow->right - prcNewWindow->left, prcNewWindow->bottom - prcNewWindow->top,
					SWP_NOZORDER | SWP_NOACTIVATE);
				return 0;
			}
			case WM_CLOSE:
			{
				m_shouldClose = true;
				if (m_closeCallback)
				{
					m_closeCallback();
				}
				return 0;
			}
			case WM_SIZE:
			{
				if (wParam == SIZE_MINIMIZED)
				{
					m_isMinimized = true;
				}
				else
				{
					m_isMinimized = false;
					m_width = LOWORD(lParam);
					m_height = HIWORD(lParam);
					if (m_resizeCallback && m_width > 0 && m_height > 0)
					{
						m_resizeCallback(m_width, m_height);
					}
				}
				return 0;
			}
			case WM_SETFOCUS:
				m_isFocused = true;
				return 0;
			case WM_KILLFOCUS:
				m_isFocused = false;
				// The key-up of a modifier released in another window never reaches us; without this a stuck Ctrl
				// would turn plain N/S/Z into New Scene/Save/Undo.
				for (KeyCode modifier : {KeyCode::LeftShift, KeyCode::RightShift, KeyCode::LeftControl,
						 KeyCode::RightControl, KeyCode::LeftAlt, KeyCode::RightAlt})
				{
					Input::onKeyUp(modifier);
				}
				return 0;
			case WM_KEYDOWN:
			case WM_SYSKEYDOWN:
			case WM_KEYUP:
			case WM_SYSKEYUP:
				dispatchKeyMessage(msg, wParam, lParam);
				return 0;
			case WM_LBUTTONDOWN:
				Input::onMouseButtonDown(MouseCode::Left);
				return 0;
			case WM_LBUTTONUP:
				Input::onMouseButtonUp(MouseCode::Left);
				return 0;
			case WM_RBUTTONDOWN:
				Input::onMouseButtonDown(MouseCode::Right);
				return 0;
			case WM_RBUTTONUP:
				Input::onMouseButtonUp(MouseCode::Right);
				return 0;
			case WM_MBUTTONDOWN:
				Input::onMouseButtonDown(MouseCode::Middle);
				return 0;
			case WM_MBUTTONUP:
				Input::onMouseButtonUp(MouseCode::Middle);
				return 0;
			case WM_MOUSEMOVE:
			{
				int32_t x = static_cast<short>(LOWORD(lParam));
				int32_t y = static_cast<short>(HIWORD(lParam));
				Input::onMouseMove(static_cast<float>(x), static_cast<float>(y));
				return 0;
			}
			case WM_MOUSEWHEEL:
			{
				float delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / static_cast<float>(WHEEL_DELTA);
				Input::onMouseScroll(delta);
				return 0;
			}
			case WM_DESTROY:
				PostQuitMessage(0);
				return 0;
		}

		return DefWindowProcW(hwnd, msg, wParam, lParam);
	}
}
