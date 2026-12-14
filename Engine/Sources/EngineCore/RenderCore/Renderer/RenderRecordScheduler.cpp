#include "RenderRecordScheduler.h"

#include <Development/Profiler.h>
#include <RenderProxy/ViewProxy.h>
#include <RHI/IRCommandList.h>
#include <RHI/IRRHIDevice.h>

namespace PigeonEngine
{

	FRenderRecordScheduler::FRenderRecordScheduler()
	{
	}

	FRenderRecordScheduler::~FRenderRecordScheduler()
	{
		Shutdown();
	}

	void FRenderRecordScheduler::Initialize(IRRHIDevice* InDevice, const UINT32 InRecorderNum)
	{
		Shutdown();

		Device = InDevice;
		RecorderNum = InRecorderNum;
		if (RecorderNum < 1u)
		{
			RecorderNum = 1u;
		}
		if (RecorderNum > RHI_MAX_RECORD_THREAD_NUM)
		{
			RecorderNum = RHI_MAX_RECORD_THREAD_NUM;
		}
		if (Device)
		{
			const UINT32 DeviceRecorderNum = Device->GetMaxRecordThreadNum();
			if (RecorderNum > DeviceRecorderNum)
			{
				RecorderNum = ((DeviceRecorderNum > 0u) ? DeviceRecorderNum : 1u);
			}
		}
	}

	void FRenderRecordScheduler::Shutdown()
	{
		RecorderNum = 1u;
		Device = nullptr;
		FrameData = nullptr;
		RecordedLists.SetNum(0);
	}

	void FRenderRecordScheduler::BeginFrame(FFrameRenderData& InFrameData)
	{
		FrameData = &InFrameData;
		RecordedLists.SetNum(0);
	}

	void FRenderRecordScheduler::EndFrame()
	{
		RecordedLists.SetNum(0);
		FrameData = nullptr;
	}

	void FRenderRecordScheduler::ExecuteStage(const ERenderPassStageType InStage, const TArray<FRecordTask>& InTasks
		, const TFunction<void(IRCommandList*)>& InRecordSync)
	{
		(void)InStage;
		if ((!Device) || (!FrameData))
		{
			return;
		}

		// The sync stream owns the stage's transitions and clears. It is replayed before every
		// task stream of the stage, so a task stream can assume the state it was planned for.
		IRCommandList* SyncList = Device->AcquireCommandList(ERHIRecordScopeType::RHI_RECORD_SCOPE_STAGE_SYNC
			, static_cast<UINT32>(InStage));
		if (SyncList)
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_RECORD_STAGE_SYNC);
			if (InRecordSync)
			{
				InRecordSync(SyncList);
			}
			SyncList->Close();
			RecordedLists.Add(SyncList);
		}

		const UINT32 TaskNum = InTasks.Num<UINT32>();
		if (TaskNum == 0u)
		{
			return;
		}
		PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_RECORD_STAGE_TASKS);
		const CHAR* StageName = GetRenderPassStageName(InStage);

		// Contiguous ranges keep each recorder's state cache useful: a run of tasks from one
		// pass instance stays on the same stream, so consecutive items still share bindings.
		const UINT32 ChunkNum = (TaskNum + RecorderNum - 1u) / RecorderNum;
		for (UINT32 RecorderIndex = 0u; RecorderIndex < RecorderNum; RecorderIndex++)
		{
			const UINT32 TaskBegin = RecorderIndex * ChunkNum;
			if (TaskBegin >= TaskNum)
			{
				break;
			}
			const UINT32 TaskEnd = EMath::Min(TaskBegin + ChunkNum, TaskNum);

			// The worker scope selects the external record policy; a caller never chooses a mode.
			IRCommandList* List = Device->AcquireCommandList(ERHIRecordScopeType::RHI_RECORD_SCOPE_WORKER, RecorderIndex);
			if (!List)
			{
				continue;
			}

			FPassViewContext Context;
			Context.CommandList		= List;
			Context.RecorderIndex	= RecorderIndex;
			Context.FrameIndex		= FrameData->GetFrameIndex();
			Context.FrameData		= FrameData;
			Context.StateCache.CommandList = List;

			if (StageName != nullptr)
			{
				List->BeginGPUEvent(EString(StageName));
			}
			for (UINT32 TaskIndex = TaskBegin; TaskIndex < TaskEnd; TaskIndex++)
			{
				RecordOneTask(Context, InTasks[TaskIndex]);
			}
			if (StageName != nullptr)
			{
				List->EndGPUEvent();
			}
			List->Close();
			RecordedLists.Add(List);
		}
	}

	void FRenderRecordScheduler::RecordOneTask(FPassViewContext& InOutContext, const FRecordTask& InTask) const
	{
		if ((!InTask.Pass) || (!InTask.Instance) || (!InOutContext.CommandList))
		{
			return;
		}
		if (InOutContext.Instance != InTask.Instance)
		{
			// The pass opens its own capture group and profiler record while it dispatches.
			InOutContext.Instance	= InTask.Instance;
			InOutContext.View		= InTask.Instance->View;
			InOutContext.ViewData	= InTask.Instance->ViewData;
			InOutContext.PassDesc	= &(InTask.Pass->GetPassDesc());
			InOutContext.Targets	= InTask.Instance->Targets;
			InOutContext.SceneData	= ((InTask.Instance->View != nullptr) ? &(InTask.Instance->View->GetViewDataTable()) : nullptr);
			InOutContext.StateCache = FPrimitiveDrawStateCache();
			InOutContext.StateCache.CommandList = InOutContext.CommandList;
		}
		// The range belongs to the task rather than to the instance: several tasks share one
		// instance's items, so the pass reads the slice this dispatch is responsible for.
		InOutContext.WorkItems		= &(InTask.Instance->Items);
		InOutContext.WorkItemBegin	= InTask.ItemBegin;
		InOutContext.WorkItemEnd	= InTask.ItemEnd;
		InTask.Pass->Dispatch(InOutContext);
	}

}	// namespace PigeonEngine
