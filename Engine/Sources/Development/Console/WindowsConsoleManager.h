#pragma once

#include <Base/DataStructure/ObjectBase.h>

#if !(ENGINE_SHIPPING_MODE)

#include <CoreMinimal.h>
#include <MultiThread/Mutex.h>
#include <MultiThread/Thread.h>

namespace PigeonEngine
{

	enum DConsoleTextType : UINT8
	{
		CONSOLE_TEXT_NORMAL		= 0,
		CONSOLE_TEXT_WARNING	= 1,
		CONSOLE_TEXT_ERROR		= 2,
	};

	struct FConsoleLine
	{
		FConsoleLine() = default;
		FConsoleLine(const EString& InText, DConsoleTextType InType);

		EString				Text;
		DConsoleTextType	Type = DConsoleTextType::CONSOLE_TEXT_NORMAL;
	};

	/*
	* Development console window. WriteLine only enqueues the line; a writer thread performs the
	* console I/O, so a console paused by a text selection cannot stall a game, render or recorder
	* thread. The file log is untouched - this class is another display sink, not a replacement.
	*/
	class DWindowsConsoleManager : public EManagerBase
	{
		CLASS_MANAGER_VIRTUAL_SINGLETON_BODY(DWindowsConsoleManager)
	public:
		void Initialize() override;
		void ShutDown() override;

		// Thread safe. Returns immediately after the line enters the queue.
		void WriteLine(const EString& InText, DConsoleTextType InType);
	private:
		void WriterLoop();
		void WriteOneLine(const FConsoleLine& InLine);
		void RestoreConsole();
	private:
		// Bounds what a console paused by a selection can hold. New lines are dropped past this,
		// and the writer reports the count when output resumes.
		static constexpr INT32 PendingLineMaximum = 4096;
		// A selection pauses console output without signalling anything, so the writer polls. The
		// same period bounds how long ShutDown waits for the worker to notice a stop request.
		static constexpr DWORD WriterPollTimeMilliseconds = 100;

		HANDLE					OutputHandle = nullptr;
		HANDLE					WakeEvent = nullptr;
		DWORD					DefaultAttributes = 0;
		BOOL32					bIsActive = FALSE;
		BOOL32					bOwnsConsole = FALSE;
		TArray<FConsoleLine>	PendingLines;
		INT32					DroppedLineNum = 0;
		EMutex					PendingMutex;
		// Declared last so it is destroyed before the queue and the mutex it uses.
		EThread					WriterThread;
	};

}   // namespace PigeonEngine

#endif
