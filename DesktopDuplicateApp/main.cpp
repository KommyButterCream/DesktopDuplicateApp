#include "DesktopDuplicateApp.h"

#include <Windows.h>
#include <conio.h>
#include <objbase.h>

#include <atomic> // for std::atomic_bool
#include <chrono> // for std::chrono::steady_clock, std::chrono::seconds
#include <cstdint> // for std::uint64_t
#include <ios> // for std::hex
#include <iostream> // for std::cout, std::cerr
#include <string> // for std::string
#include <string_view> // for std::string_view

#pragma comment(lib, "ole32.lib")

namespace
{
	std::atomic_bool stopping = false;

	BOOL WINAPI ConsoleHandler(DWORD type)
	{
		if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT && type != CTRL_CLOSE_EVENT)
		{
			return FALSE;
		}

		stopping.store(true);

		return TRUE;
	}

	LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
	{
		if (message == WM_CLOSE)
		{
			// 캡처와 렌더 스레드를 정리한 후 부모 창을 파괴한다.
			stopping.store(true);

			return 0;
		}

		auto* app = reinterpret_cast<DesktopDuplicateApp*>(GetWindowLongPtrW(window, GWLP_USERDATA));
		if (app && message == WM_SIZE && wParam != SIZE_MINIMIZED)
		{
			RECT bounds{};
			if (!GetClientRect(window, &bounds) || FAILED(app->Resize(bounds)))
			{
				PostQuitMessage(1);
			}

			return 0;
		}

		return DefWindowProcW(window, message, wParam, lParam);
	}

	HRESULT Run(DesktopDuplicateApp& app, HWND window, bool verify)
	{
		using Clock = std::chrono::steady_clock;
		const auto start = Clock::now();
		auto nextStats = start + std::chrono::seconds(5);
		std::uint64_t beforeResize = 0;
		std::string command;
		DWORD mode{};
		const bool console = !verify && GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode);

		while (!stopping.load() && SUCCEEDED(app.GetResult()))
		{
			MSG message{};
			while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
			{
				if (message.message == WM_QUIT)
				{
					return E_ABORT;
				}

				TranslateMessage(&message);
				DispatchMessageW(&message);
			}

			if (console && _kbhit())
			{
				const int key = _getche();
				if (key == '\r')
				{
					std::cout << '\n';
					if (command == "quit")
					{
						return S_OK;
					}

					if (command == "stats")
					{
						app.PrintStats();
					}

					command.clear();
				}
				else if (key == '\b' && !command.empty())
				{
					command.pop_back();
				}
				else if (key >= 32 && key < 127 && command.size() < 64)
				{
					command.push_back(static_cast<char>(key));
				}
			}

			const auto now = Clock::now();
			if (verify)
			{
				if (now - start > std::chrono::seconds(12))
				{
					return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
				}

				if (!beforeResize && app.GetPresentedCount())
				{
					beforeResize = app.GetPresentedCount();
					if (!SetWindowPos(window, nullptr, 0, 0, 640, 400, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER))
					{
						return HRESULT_FROM_WIN32(GetLastError());
					}
				}
				else if (beforeResize && app.GetPresentedCount() >= beforeResize + 3)
				{
					app.PrintStats();

					return S_OK;
				}
			}
			else if (now >= nextStats)
			{
				app.PrintStats();
				nextStats = now + std::chrono::seconds(5);
			}

			MsgWaitForMultipleObjectsEx(0, nullptr, 30, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
		}

		return verify && SUCCEEDED(app.GetResult()) ? E_ABORT : app.GetResult();
	}

	HRESULT Start(bool verify)
	{
		DesktopDuplicateApp app;
		WNDCLASSW wc{};
		wc.lpfnWndProc = WindowProc;
		wc.hInstance = GetModuleHandleW(nullptr);
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.lpszClassName = L"DesktopDuplicateApp";
		if (!RegisterClassW(&wc))
		{
			return HRESULT_FROM_WIN32(GetLastError());
		}

		HWND window = CreateWindowExW(
		    0,
		    wc.lpszClassName,
		    L"Desktop Duplicate",
		    WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
		    CW_USEDEFAULT,
		    CW_USEDEFAULT,
		    verify ? 480 : 1280,
		    verify ? 320 : 800,
		    nullptr,
		    nullptr,
		    wc.hInstance,
		    nullptr);
		if (!window)
		{
			return HRESULT_FROM_WIN32(GetLastError());
		}

		HRESULT result = app.Initialize(window);
		if (SUCCEEDED(result))
		{
			SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&app));
			ShowWindow(window, verify ? SW_SHOWNOACTIVATE : SW_SHOW);
			result = Run(app, window, verify);
			SetWindowLongPtrW(window, GWLP_USERDATA, 0);
		}

		const HRESULT shutdown = app.Shutdown();
		DestroyWindow(window);

		return FAILED(result) ? result : shutdown;
	}
}

int main(int argc, char** argv)
{
	const bool verify = argc == 2 && std::string_view(argv[1]) == "--verify";
	HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	if (SUCCEEDED(result))
	{
		SetConsoleCtrlHandler(ConsoleHandler, TRUE);
		try
		{
			result = Start(verify);
		}
		catch (...)
		{
			result = E_FAIL;
		}

		SetConsoleCtrlHandler(ConsoleHandler, FALSE);
		CoUninitialize();
	}

	if (FAILED(result))
	{
		std::cerr << "DesktopDuplicateApp failed 0x" << std::hex << static_cast<unsigned long>(result) << '\n';

		return 1;
	}

	if (verify)
	{
		std::cout << "PASS capture, presentation, resize and shutdown\n";
	}

	return 0;
}
