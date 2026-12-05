#include "WindowsConsoleManager.h"

#if !(ENGINE_SHIPPING_MODE)

namespace PigeonEngine
{

	static void RegisterClassTypes()
	{
		RegisterClassType<DWindowsConsoleManager, EManagerBase>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	static WORD GetConsoleTextAttributes(DConsoleTextType InType, WORD InDefaultAttributes)
	{
		switch (InType)
		{
		case DConsoleTextType::CONSOLE_TEXT_WARNING:
			return static_cast<WORD>(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY);
		case DConsoleTextType::CONSOLE_TEXT_ERROR:
			return static_cast<WORD>(FOREGROUND_RED | FOREGROUND_INTENSITY);
		default:
			return InDefaultAttributes;
		}
	}

	static BOOL32 IsConsoleSelectionActive()
	{
		CONSOLE_SELECTION_INFO SelectionInfo = {};
		if (::GetConsoleSelectionInfo(&SelectionInfo) == FALSE)
		{
			return FALSE;
		}
		const DWORD SelectionFlags = (CONSOLE_SELECTION_NOT_EMPTY | CONSOLE_SELECTION_IN_PROGRESS);
		return (((SelectionInfo.dwFlags & SelectionFlags) != 0u) ? TRUE : FALSE);
	}

	// The console is a log view. A copy keystroke must not stop the engine, so the signals that
	// would terminate the process are swallowed; a close event still takes the default path.
	static BOOL WINAPI ConsoleControlHandler(DWORD InEventType)
	{
		if ((InEventType == CTRL_C_EVENT) || (InEventType == CTRL_BREAK_EVENT))
		{
			return TRUE;
		}
		return FALSE;
	}

	FConsoleLine::FConsoleLine(const EString& InText, DConsoleTextType InType)
		:
		Text(InText),
		Type(InType)
	{
	}

	DWindowsConsoleManager::DWindowsConsoleManager()
		: WriterThread(EString(PE_TEXT("ConsoleWriter")))
	{

	}

	DWindowsConsoleManager::~DWindowsConsoleManager()
	{

	}

	void DWindowsConsoleManager::Initialize()
	{
		EManagerBase::Initialize();

		// A GUI process started from Explorer has no console, while one started from a terminal
		// or Visual Studio may already own one. AllocConsole only succeeds in the first case;
		// CONOUT$ addresses the console in both cases and does not follow redirected stdout.
		this->bOwnsConsole = (::AllocConsole() != FALSE) ? TRUE : FALSE;
		this->OutputHandle = ::CreateFileA("CONOUT$", GENERIC_READ | GENERIC_WRITE
			, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
		if ((this->OutputHandle == nullptr) || (this->OutputHandle == INVALID_HANDLE_VALUE))
		{
			if (this->bOwnsConsole != FALSE)
			{
				::FreeConsole();
				this->bOwnsConsole = FALSE;
			}
			return;
		}

		CONSOLE_SCREEN_BUFFER_INFO BufferInfo = {};
		if (::GetConsoleScreenBufferInfo(this->OutputHandle, &BufferInfo) != FALSE)
		{
			this->DefaultAttributes = BufferInfo.wAttributes;
		}
		else
		{
			this->DefaultAttributes = static_cast<DWORD>(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
		}

		this->WakeEvent = ::CreateEvent(nullptr, TRUE, FALSE, nullptr);
		if (this->WakeEvent == nullptr)
		{
			this->RestoreConsole();
			return;
		}

		if (this->bOwnsConsole != FALSE)
		{
			::SetConsoleTitle(PE_TEXT("PigeonEngine Console"));
			::SetConsoleCtrlHandler(ConsoleControlHandler, TRUE);

			// Best effort: a stray close of the log window should not end the editor. A host that
			// does not own this system menu (Windows Terminal, Alt+F4) can still close it.
			HWND ConsoleWindow = ::GetConsoleWindow();
			if (ConsoleWindow != nullptr)
			{
				HMENU ConsoleMenu = ::GetSystemMenu(ConsoleWindow, FALSE);
				if (ConsoleMenu != nullptr)
				{
					::DeleteMenu(ConsoleMenu, SC_CLOSE, MF_BYCOMMAND);
				}
			}
		}

		{
			EScopedLock PendingScope(this->PendingMutex);
			this->bIsActive = TRUE;
		}
		this->WriterThread.Start([this]() -> void
		{
			this->WriterLoop();
		});
	}

	void DWindowsConsoleManager::ShutDown()
	{
		{
			EScopedLock PendingScope(this->PendingMutex);
			this->bIsActive = FALSE;
		}

		if (this->WriterThread.IsStarted() != FALSE)
		{
			this->WriterThread.RequestStop();
			if (this->WakeEvent != nullptr)
			{
				::SetEvent(this->WakeEvent);
			}
			this->WriterThread.Join();
		}

		if (this->bOwnsConsole != FALSE)
		{
			::SetConsoleCtrlHandler(ConsoleControlHandler, FALSE);
		}
		this->RestoreConsole();

		if (this->WakeEvent != nullptr)
		{
			::CloseHandle(this->WakeEvent);
			this->WakeEvent = nullptr;
		}

		{
			EScopedLock PendingScope(this->PendingMutex);
			this->PendingLines.SetNum(0);
			this->DroppedLineNum = 0;
		}

		EManagerBase::ShutDown();
	}

	void DWindowsConsoleManager::WriteLine(const EString& InText, DConsoleTextType InType)
	{
		EScopedLock PendingScope(this->PendingMutex);
		if (this->bIsActive == FALSE)
		{
			return;
		}
		if (this->PendingLines.Num<INT32>() >= DWindowsConsoleManager::PendingLineMaximum)
		{
			this->DroppedLineNum++;
			return;
		}
		this->PendingLines.Add(FConsoleLine(InText, InType));
		// Set while the queue is locked, so the handle cannot be closed between the append and
		// the wake.
		::SetEvent(this->WakeEvent);
	}

	void DWindowsConsoleManager::WriterLoop()
	{
		while (TRUE)
		{
			const BOOL8 bStopRequested = this->WriterThread.IsStopRequested();
			const BOOL32 bSelectionActive = IsConsoleSelectionActive();

			TArray<FConsoleLine> Batch;
			INT32 DroppedLineCount = 0;
			{
				EScopedLock PendingScope(this->PendingMutex);
				if ((bSelectionActive == FALSE) && (this->PendingLines.Num<INT32>() > 0))
				{
					Batch.Append(EMemory::Move(this->PendingLines));
					DroppedLineCount = this->DroppedLineNum;
					this->DroppedLineNum = 0;
				}
				if ((Batch.Num<INT32>() == 0) && (bStopRequested != FALSE))
				{
					break;
				}
			}

			if (DroppedLineCount > 0)
			{
				const EString NoticeText = EString(PE_TEXT("[Console] ")) + EString::FromInt(static_cast<UINT32>(DroppedLineCount))
					+ EString(PE_TEXT(" log lines were dropped because the console queue was full."));
				const FConsoleLine NoticeLine(NoticeText, DConsoleTextType::CONSOLE_TEXT_WARNING);
				this->WriteOneLine(NoticeLine);
			}

			for (INT32 Index = 0, LineNum = Batch.Num<INT32>(); Index < LineNum; Index++)
			{
				this->WriteOneLine(Batch[Index]);
			}

			if (Batch.Num<INT32>() > 0)
			{
				continue;
			}

			// The event only shortens the wake latency; the timeout is what lets a stop request and
			// a selection that clears without new output be observed.
			::WaitForSingleObject(this->WakeEvent, DWindowsConsoleManager::WriterPollTimeMilliseconds);
			::ResetEvent(this->WakeEvent);
		}
	}

	void DWindowsConsoleManager::WriteOneLine(const FConsoleLine& InLine)
	{
		if ((this->OutputHandle == nullptr) || (this->OutputHandle == INVALID_HANDLE_VALUE))
		{
			return;
		}

		const INT32 TextLength = static_cast<INT32>(InLine.Text.Length());
		INT32 WideLength = 0;
		if (TextLength > 0)
		{
			// The engine's narrow strings follow the ANSI Win32 APIs it already uses, so ACP is the
			// matching conversion here; the console code page itself is left alone.
			WideLength = ::MultiByteToWideChar(CP_ACP, 0, *InLine.Text, TextLength, nullptr, 0);
			if (WideLength <= 0)
			{
				return;
			}
		}

		TArray<WCHAR> WideText;
		WideText.SetNum(WideLength + 2);
		if (WideLength > 0)
		{
			::MultiByteToWideChar(CP_ACP, 0, *InLine.Text, TextLength, WideText.GetData(), WideLength);
		}
		WideText[WideLength] = '\r';
		WideText[WideLength + 1] = '\n';

		::SetConsoleTextAttribute(this->OutputHandle, GetConsoleTextAttributes(InLine.Type, static_cast<WORD>(this->DefaultAttributes)));
		DWORD WrittenCharNum = 0;
		::WriteConsoleW(this->OutputHandle, WideText.GetData(), static_cast<DWORD>(WideLength + 2), &WrittenCharNum, nullptr);
		::SetConsoleTextAttribute(this->OutputHandle, static_cast<WORD>(this->DefaultAttributes));
	}

	void DWindowsConsoleManager::RestoreConsole()
	{
		if ((this->OutputHandle != nullptr) && (this->OutputHandle != INVALID_HANDLE_VALUE))
		{
			::SetConsoleTextAttribute(this->OutputHandle, static_cast<WORD>(this->DefaultAttributes));
			// The handle comes from CreateFile(CONOUT$), so it belongs to this manager even when
			// the console itself was already present before AllocConsole.
			::CloseHandle(this->OutputHandle);
		}
		if (this->bOwnsConsole != FALSE)
		{
			::FreeConsole();
		}
		this->OutputHandle = nullptr;
		this->DefaultAttributes = 0;
		this->bOwnsConsole = FALSE;
	}

}   // namespace PigeonEngine

#endif
