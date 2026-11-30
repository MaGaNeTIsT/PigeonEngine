#include "Main.h"
#include "MainManager.h"
#include <Base/Timer/Timer.h>
#include <Config/EngineConfig.h>
#if ENGINE_EDITOR_ONLY
#include "../../../EngineThirdParty/imGUI/Headers/imGUIManager.h"
#endif

LRESULT CALLBACK WndProc(HWND hWnd, UINT32 uMsg, WPARAM wParam, LPARAM lParam);

INT32 APIENTRY WinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPSTR lpCmdLine, _In_ INT32 nCmdShow)
{
#if ENGINE_EDITOR_ONLY
	// The editor is expected to span monitors with different DPI settings. Without per-monitor
	// awareness Windows virtualizes coordinates per monitor and the desktop is a discontinuous
	// space for this process - a panel dragged between displays can land on a position that
	// maps outside every monitor. Physical coordinates keep the space continuous. The UI keeps
	// a single scale derived from the main window's monitor (see CImGUIManager::InitWnd).
	if (!::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
	{
		::SetProcessDPIAware();
	}
#endif

	HWND windowHandle; WNDCLASSEX wcex = {};
	{
		wcex.cbSize			= sizeof(WNDCLASSEXW);
		wcex.style			= CS_HREDRAW | CS_VREDRAW;
		wcex.lpfnWndProc	= WndProc;
		wcex.cbClsExtra		= 0;
		wcex.cbWndExtra		= 0;
		wcex.hInstance		= hInstance;
		wcex.hIcon			= NULL;
		wcex.hCursor		= LoadCursor(NULL, IDC_ARROW);
		wcex.hbrBackground	= (HBRUSH)(COLOR_BACKGROUND + 1);
		wcex.lpszMenuName	= NULL;
		wcex.lpszClassName	= PE_TEXT("PigeonEngine");
		wcex.hIconSm		= NULL;
		if (!::RegisterClassEx(&wcex))
		{
			return TRUE;
		}
		RECT clientRect = { 0, 0, static_cast<LONG>(PigeonEngine::EEngineSettings::ENGINE_SCREEN_WIDTH), static_cast<LONG>(PigeonEngine::EEngineSettings::ENGINE_SCREEN_HEIGHT) };
#if ENGINE_EDITOR_ONLY
		constexpr DWORD WindowStyle = WS_OVERLAPPEDWINDOW;
#else
		constexpr DWORD WindowStyle = WS_OVERLAPPEDWINDOW ^ (WS_MAXIMIZEBOX | WS_THICKFRAME);
#endif
		::AdjustWindowRect(&clientRect, WindowStyle, FALSE);
		windowHandle = ::CreateWindowEx(
			0,
			PE_TEXT("PigeonEngine"),
			PE_TEXT("PigeonEngineWindow"),
			WindowStyle,
			CW_USEDEFAULT,
			CW_USEDEFAULT,
			clientRect.right - clientRect.left,
			clientRect.bottom - clientRect.top,
			NULL,
			NULL,
			hInstance,
			NULL);
	}

	PigeonEngine::EMainManager* MainManager = PigeonEngine::EMainManager::GetManagerSingleton();
	MainManager->SetInitializer(windowHandle);
	MainManager->Initialize();

	MainManager->Init();

	DOUBLE currentTime, fixedLastTime, updateLastTime, fixedStepTime, updateStepTime;
	fixedStepTime	= static_cast <DOUBLE>(1) / static_cast<DOUBLE>(PigeonEngine::EEngineSettings::ENGINE_FIXED_UPDATE_FRAME);
	updateStepTime	= static_cast <DOUBLE>(1) / static_cast<DOUBLE>(PigeonEngine::EEngineSettings::ENGINE_UPDATE_FRAME);
	currentTime = fixedLastTime = updateLastTime = MainManager->GetWindowTimer().GetClockTime();

	// register mouse raw input device
	RAWINPUTDEVICE rid;
	rid.usUsagePage	= 0x01; // mouse page
	rid.usUsage		= 0x02; // mouse usage
	rid.dwFlags		= 0;
	rid.hwndTarget	= nullptr;
	::RegisterRawInputDevices(&rid, 1, sizeof(rid));

#if ENGINE_EDITOR_ONLY
	::ShowWindow(windowHandle, SW_SHOWMAXIMIZED);
	::UpdateWindow(windowHandle);
	{
		RECT ClientRect = {};
		::GetClientRect(windowHandle, &ClientRect);
		const UINT32 MaxWidth  = static_cast<UINT32>(ClientRect.right);
		const UINT32 MaxHeight = static_cast<UINT32>(ClientRect.bottom);
		if (MaxWidth > 0u && MaxHeight > 0u)
		{
			PigeonEngine::EMainManager::GetManagerSingleton()->OnWindowResized(MaxWidth, MaxHeight);
		}
	}
#else
	::ShowWindow(windowHandle, nCmdShow);
	::UpdateWindow(windowHandle);
#endif

	MSG msg;
	while (TRUE)
	{
		if (::PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
		{
			if (msg.message == WM_QUIT)
			{
				break;
			}
			else
			{
				const BOOL bShouldTranslateMessage =
					(msg.wParam != VK_PROCESSKEY) ||
					(msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN && msg.message != WM_KEYUP && msg.message != WM_SYSKEYUP) ||
					PigeonEngine::EInput::IsTextInputEnabled();
				if (bShouldTranslateMessage)
				{
					::TranslateMessage(&msg);
				}
				::DispatchMessage(&msg);
			}
		}
		else
		{
			MainManager->UpdateManager();
			currentTime = MainManager->GetWindowTimer().GetClockTime();
			if ((currentTime - fixedLastTime) >= fixedStepTime)
			{
				fixedLastTime = currentTime;
				MainManager->FixedUpdate();
			}
			if ((currentTime - updateLastTime) >= updateStepTime)
			{
				updateLastTime = currentTime;
				MainManager->Update();
				MainManager->Draw();
				if (MainManager->IsDeviceLost() != FALSE)
				{
					// The device is gone; Update already stopped the render thread. Leave the
					// loop and let the normal teardown release everything before returning.
					break;
				}
				if (MainManager->ProcessRestartRequest() == FALSE)
				{
					// A requested restart could not bring the engine back up. The teardown below
					// still runs, so the process leaves cleanly instead of spinning in a
					// half-initialized frame loop.
					break;
				}
			}
		}
	}

	MainManager->Uninit();

	::UnregisterClass(PE_TEXT("PigeonEngine"), wcex.hInstance);

	MainManager->ShutDown();

	return ((MainManager->IsDeviceLost() != FALSE) ? 1 : (INT32)msg.wParam);
}

#if ENGINE_EDITOR_ONLY
static PigeonEngine::CImGUIManager* GImGUIManager = PigeonEngine::CImGUIManager::GetManagerSingleton();
#endif

LRESULT CALLBACK WndProc(HWND hWnd, UINT32 uMsg, WPARAM wParam, LPARAM lParam)
{
#if ENGINE_EDITOR_ONLY
	if (GImGUIManager)
	{
		if (GImGUIManager->WndProcHandler(hWnd, uMsg, wParam, lParam))
		{
			return TRUE;
		}
	}
#endif

	switch(uMsg)
	{
	case WM_DESTROY:
		::PostQuitMessage(0);
		break;
#if ENGINE_EDITOR_ONLY
	case WM_EXITSIZEMOVE:
	{
		RECT ClientRect = {};
		::GetClientRect(hWnd, &ClientRect);
		const UINT32 NewWidth  = static_cast<UINT32>(ClientRect.right  - ClientRect.left);
		const UINT32 NewHeight = static_cast<UINT32>(ClientRect.bottom - ClientRect.top);
		PigeonEngine::EMainManager::GetManagerSingleton()->OnWindowResized(NewWidth, NewHeight);
		break;
	}
#endif
#if 0
	case WM_KEYDOWN:
		switch(wParam)
		{
		case VK_ESCAPE:
			::DestroyWindow(hWnd);
			break;
		}
		break;
#endif
	default:
		break;
	}

	return (PigeonEngine::EMainManager::HandleMsg(hWnd, uMsg, wParam, lParam));
}
