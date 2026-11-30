#include "EditorLogManager.h"
#if !(ENGINE_SHIPPING_MODE)
#include "Base/Timer/Timer.h"
#include <Development/Console/WindowsConsoleManager.h>

namespace PigeonEngine
{

	static void RegisterClassTypes()
	{
		RegisterClassType<EEditorLogManager, EManagerBase>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	static DConsoleTextType GetConsoleTextType(ELogType InType)
	{
		switch (InType)
		{
		case ELogType::ELT_ERROR:
			return DConsoleTextType::CONSOLE_TEXT_ERROR;
		case ELogType::ELT_WARNING:
			return DConsoleTextType::CONSOLE_TEXT_WARNING;
		default:
			return DConsoleTextType::CONSOLE_TEXT_NORMAL;
		}
	}

	static EString FormatLogLine(ELogType InType, const EString& InLog, const EngineSystemTime::ESystemTime& InTimeStamp)
	{
		const EString TimeStampStr = EString(PE_TEXT("[")) + InTimeStamp.AsString() + EString(PE_TEXT("]"));
		EString Output;
		if (InType == ELogType::ELT_LOG)
		{
			Output = TimeStampStr + EString(PE_TEXT(" ")) + EString(PE_TEXT("Logs:")) + InLog;
		}
		else
		{
			Output = TimeStampStr + EString(PE_TEXT(" ")) + (InType == ELogType::ELT_ERROR ? EString(PE_TEXT("Error:")) : EString(PE_TEXT("Warning:"))) + InLog;
		}
		return Output;
	}

	EEditorLogManager::EEditorLogManager()
	{

	}

	EEditorLogManager::~EEditorLogManager()
	{

	}

	void EEditorLogManager::Initialize()
	{
		EManagerBase::Initialize();
		EString TimeStamp = EngineSystemTime::Now().AsString();
		TimeStamp = TimeStamp.Replace(EString(PE_TEXT(":")), EString(PE_TEXT("-")));
		TimeStamp = TimeStamp.Replace(EString(PE_TEXT(" ")), EString(PE_TEXT("_")));
		LogFilePath = EString(EBaseSettings::EDITOR_LOGS_PATH) + TimeStamp + EString(PE_TEXT("_Log.txt"));
	}

	void EEditorLogManager::ShutDown()
	{
#if ENGINE_EDITOR_ONLY
		WriteDownLogs();
#endif

		EManagerBase::ShutDown();
	}

	void EEditorLogManager::Init()
	{
	}

	void EEditorLogManager::Uninit()
	{
	}

	void EEditorLogManager::FlushLogs()
	{
		// Keeps the pending tail short without paying an append per line; a burst inside one frame
		// is bounded by the batch size in AddALog.
		EScopedLock LogScope(LogMutex);
		this->WriteLogsToFile();
	}

	// A block of lines costs one append instead of one per line. The shader compiler prints about
	// 160 lines per stage, and an append opens, writes and closes the file, so a cold cook spent
	// seconds on the log alone. The batch bounds what a killed process can lose.
	PE_CONSTEXPR_STATIC INT32 EDITOR_LOG_FLUSH_BATCH_LINE_NUM = 64;

	void EEditorLogManager::AddALog(ELogType Type, const EString& NewLog)
	{
		const EString Line = FormatLogLine(Type, NewLog, EngineSystemTime::Now());
		{
			EScopedLock LogScope(LogMutex);
			this->PendingLogLines.Add(Line);

			// Write through, in batches: the log is the editor's only diagnostic channel, so an error
			// is on disk at once, while ordinary lines cost one append per batch rather than per line.
			if ((Type == ELogType::ELT_ERROR) || (this->PendingLogLines.Num<INT32>() >= EDITOR_LOG_FLUSH_BATCH_LINE_NUM))
			{
				this->WriteLogsToFile();
			}
		}

		// The console gets the complete stream. It costs no frame time, so there is no reason to
		// keep the compiler progress out of it.
		DWindowsConsoleManager::GetManagerSingleton()->WriteLine(Line, GetConsoleTextType(Type));
	}

	void EEditorLogManager::WriteLogsToFile()
	{
		if (this->PendingLogLines.Num<INT32>() == 0)
		{
			return;
		}

		// Fallback: if Initialize() was never called, generate the path now
		if (this->LogFilePath.Length() == 0u)
		{
			EString TimeStamp = EngineSystemTime::Now().AsString();
			TimeStamp = TimeStamp.Replace(EString(PE_TEXT(":")), EString(PE_TEXT("-")));
			TimeStamp = TimeStamp.Replace(EString(PE_TEXT(" ")), EString(PE_TEXT("_")));
			this->LogFilePath = EString(EBaseSettings::EDITOR_LOGS_PATH) + TimeStamp + EString(PE_TEXT("_Log.txt"));
		}

		EString Str;
		for (INT32 Index = 0, LogNum = this->PendingLogLines.Num<INT32>(); Index < LogNum; Index++)
		{
			Str += this->PendingLogLines[Index] + EString(PE_TEXT("\n"));
		}

		EFileHelper::SaveStringToFile(this->LogFilePath, Str, TRUE, TRUE);
		this->PendingLogLines.SetNum(0);
	}

	void EEditorLogManager::WriteDownLogs()
	{
		// Everything but a possible tail is on disk already; flush that tail before the file
		// rotation below.
		{
			EScopedLock LogScope(LogMutex);
			this->WriteLogsToFile();
		}

		// Prune old log files - keep only the 5 most recent
		const EString LogDir(EBaseSettings::EDITOR_LOGS_PATH);
		TArray<EString> Folders, LogFiles;
		if (EFileHelper::ScanDirectory(LogDir, Folders, LogFiles, TRUE))
		{
			// Keep only files that match our naming pattern (contain "Log.txt")
			TArray<EString> FilteredLogs;
			const EString LogFileSuffix(PE_TEXT("Log.txt"));
			for (INT32 Index = 0, FileNum = LogFiles.Num<INT32>(); Index < FileNum; Index++)
			{
				if (LogFiles[Index].Contains(LogFileSuffix))
				{
					FilteredLogs.Add(LogFiles[Index]);
				}
			}

			// Insertion sort ascending by filename (timestamp names -> oldest first)
			for (INT32 Index = 1, FileNum = FilteredLogs.Num<INT32>(); Index < FileNum; Index++)
			{
				for (INT32 InnerIndex = Index; InnerIndex > 0 && FilteredLogs[InnerIndex] < FilteredLogs[InnerIndex - 1]; InnerIndex--)
				{
					EString Temp = FilteredLogs[InnerIndex];
					FilteredLogs[InnerIndex] = FilteredLogs[InnerIndex - 1];
					FilteredLogs[InnerIndex - 1] = Temp;
				}
			}

			// Delete oldest entries beyond the limit
			const INT32 MaxLogCount = 5;
			const INT32 NumToDelete = FilteredLogs.Num<INT32>() - MaxLogCount;
			for (INT32 Index = 0; Index < NumToDelete; Index++)
			{
				::DeleteFileA(*FilteredLogs[Index]);
			}
		}
	}

}   // namespace PigeonEngine
#endif
