#pragma once

#include <Base/DataStructure/ObjectBase.h>

#if !(ENGINE_SHIPPING_MODE)
#include "Base/DataStructure/Container/Array.h"
#include "MultiThread/Mutex.h"

namespace PigeonEngine
{

	enum ELogType : UINT8
	{
		ELT_LOG,
		ELT_WARNING,
		ELT_ERROR,
	};

	class EEditorLogManager : public EManagerBase
	{
		CLASS_MANAGER_VIRTUAL_SINGLETON_BODY(EEditorLogManager)
	public:
		void Initialize() override;
		void ShutDown() override;

		void Init();
		void Uninit();

	public:
		// Flushes the pending tail once per editor frame. The file batches on its own, but this
		// keeps what a killed process can lose bounded to one frame.
		void FlushLogs();

		void AddALog(ELogType Type, const EString& NewLog);
		void WriteDownLogs();
	private:
		// Appends every line added since the last call. The caller holds LogMutex.
		void WriteLogsToFile();
	private:
		// Only the lines not yet on disk. The console is the session view now; retaining the
		// whole session here was what the removed log window needed.
		TArray<EString> PendingLogLines;
		EString LogFilePath;
		// Both the game thread and the render thread log - a shader compile reports its
		// diagnostics from inside the draw - so the pending lines and the file they are written
		// to are guarded together. Without it the two appends race on the array's storage, which
		// is heap corruption rather than a lost line.
		EMutex LogMutex;
	};
#define PE_LOG_LOG(__Log)       { EEditorLogManager::GetManagerSingleton()->AddALog(ELogType::ELT_LOG, (__Log)); }
#define PE_LOG_WARN(__Log)      { EEditorLogManager::GetManagerSingleton()->AddALog(ELogType::ELT_WARNING, (__Log)); }
#define PE_LOG_ERROR(__Log)     { EEditorLogManager::GetManagerSingleton()->AddALog(ELogType::ELT_ERROR, (__Log)); }

}   // namespace PigeonEngine

#else

namespace PigeonEngine
{

#define PE_LOG_LOG(__Log)       {;}
#define PE_LOG_WARN(__Log)      {;}
#define PE_LOG_ERROR(__Log)     {;}

}   // namespace PigeonEngine

#endif
