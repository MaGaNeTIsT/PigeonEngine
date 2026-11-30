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

		bStopRequested.Store(FALSE);
		WorkerStates.SetNum(RecorderNum - 1u);
		for (UINT32 WorkerIndex = 0u, WorkerNum = WorkerStates.Num<UINT32>(); WorkerIndex < WorkerNum; WorkerIndex++)
		{
			WorkerStates[WorkerIndex] = EMemory::MakeUnique<FRecorderState>();
			WorkerStates[WorkerIndex]->RecorderIndex = WorkerIndex + 1u;
			FRecorderState* State = WorkerStates[WorkerIndex].get();
			State->Thread.Start([this, State]() -> void
			{
				WorkerEntry(State->RecorderIndex);
			});
		}
	}

	void FRenderRecordScheduler::Shutdown()
	{
		bStopRequested.Store(TRUE);
		for (UINT32 WorkerIndex = 0u, WorkerNum = WorkerStates.Num<UINT32>(); WorkerIndex < WorkerNum; WorkerIndex++)
		{
			if (WorkerStates[WorkerIndex])
			{
				WorkerStates[WorkerIndex]->WakeEvent.Signal();
			}
		}
		for (UINT32 WorkerIndex = 0u, WorkerNum = WorkerStates.Num<UINT32>(); WorkerIndex < WorkerNum; WorkerIndex++)
		{
			if (WorkerStates[WorkerIndex])
			{
				WorkerStates[WorkerIndex]->Thread.Join();
			}
		}
		WorkerStates.SetNum(0);
		bStopRequested.Store(FALSE);
		RecorderNum = 1u;
		Device = nullptr;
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

		// The sync list owns the stage's transitions and clears. It is submitted before every
		// task list of the stage, so a worker list can assume the state it was planned for.
		// The scope states that intent; the back-end decides which list and mode that is.
		IRCommandList* SyncList = Device->AcquireCommandList(ERHIRecordScopeType::RHI_RECORD_SCOPE_STAGE_SYNC
			, static_cast<UINT32>(InStage));
		if (SyncList)
		{
			if (InRecordSync)
			{
				InRecordSync(SyncList);
			}
			SyncList->Close();
			RecordedLists.Add(SyncList);
		}

		for (UINT32 RecorderIndex = 0u; RecorderIndex < RecorderNum; RecorderIndex++)
		{
			// The worker scope already selected the external record policy; a caller never
			// chooses a mode.
			StageLists[RecorderIndex] = Device->AcquireCommandList(ERHIRecordScopeType::RHI_RECORD_SCOPE_WORKER, RecorderIndex);
		}

		CurrentTasks = &InTasks;
		// Set before the workers wake: each of them wraps its own list in this stage's event.
		CurrentStageName = ((InTasks.Num<UINT32>() > 0u) ? GetRenderPassStageName(InStage) : nullptr);
		NextTaskIndex.Store(0u);
		PendingWorkerNum.Store(WorkerStates.Num<UINT32>());
		StageDoneEvent.Reset();

		for (UINT32 WorkerIndex = 0u, WorkerNum = WorkerStates.Num<UINT32>(); WorkerIndex < WorkerNum; WorkerIndex++)
		{
			if (WorkerStates[WorkerIndex])
			{
				WorkerStates[WorkerIndex]->WakeEvent.Signal();
			}
		}

		FPassViewContext MainContext;
		MainContext.CommandList	= StageLists[0];
		MainContext.RecorderIndex	= 0u;
		MainContext.FrameIndex		= FrameData->GetFrameIndex();
		MainContext.FrameData		= FrameData;
		if (MainContext.CommandList)
		{
			if (CurrentStageName != nullptr)
			{
				MainContext.CommandList->BeginGPUEvent(EString(CurrentStageName));
			}
			for (;;)
			{
				const UINT32 TaskIndex = NextTaskIndex.FetchAdd(1u);
				if (TaskIndex >= InTasks.Num<UINT32>())
				{
					break;
				}
				RecordOneTask(MainContext, InTasks[TaskIndex]);
			}
			if (CurrentStageName != nullptr)
			{
				MainContext.CommandList->EndGPUEvent();
			}
			MainContext.CommandList->Close();
		}

		if (WorkerStates.Num<UINT32>() > 0u)
		{
			StageDoneEvent.Wait();
		}

		for (UINT32 RecorderIndex = 0u; RecorderIndex < RecorderNum; RecorderIndex++)
		{
			if (StageLists[RecorderIndex])
			{
				RecordedLists.Add(StageLists[RecorderIndex]);
				StageLists[RecorderIndex] = nullptr;
			}
		}
		CurrentTasks = nullptr;
		CurrentStageName = nullptr;
	}

	void FRenderRecordScheduler::WorkerEntry(const UINT32 InRecorderIndex)
	{
		FPassViewContext Context;
		Context.RecorderIndex = InRecorderIndex;

		for (;;)
		{
			FRecorderState* State = WorkerStates[InRecorderIndex - 1u].get();
			if (!State)
			{
				break;
			}
			State->WakeEvent.WaitAndReset();
			if (bStopRequested.Load() != FALSE)
			{
				break;
			}
			if ((!FrameData) || (!CurrentTasks))
			{
				continue;
			}

			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_RECORD_WORKER);
			IRCommandList* List = StageLists[InRecorderIndex];
			Context.CommandList	= List;
			Context.FrameIndex	= FrameData->GetFrameIndex();
			Context.FrameData	= FrameData;
			Context.Instance	= nullptr;
			Context.StateCache	= FPrimitiveDrawStateCache();
			if (List)
			{
				Context.StateCache.CommandList = List;
				if (CurrentStageName != nullptr)
				{
					List->BeginGPUEvent(EString(CurrentStageName));
				}
				for (;;)
				{
					const UINT32 TaskIndex = NextTaskIndex.FetchAdd(1u);
					if (TaskIndex >= CurrentTasks->Num<UINT32>())
					{
						break;
					}
					RecordOneTask(Context, (*CurrentTasks)[TaskIndex]);
				}
				if (CurrentStageName != nullptr)
				{
					List->EndGPUEvent();
				}
				List->Close();
			}

			if (PendingWorkerNum.FetchSub(1u) == 1u)
			{
				StageDoneEvent.Signal();
			}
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
		// The range belongs to the task rather than to the instance: two recorders share one
		// instance's items, so the pass reads the slice this dispatch is responsible for.
		InOutContext.WorkItems		= &(InTask.Instance->Items);
		InOutContext.WorkItemBegin	= InTask.ItemBegin;
		InOutContext.WorkItemEnd	= InTask.ItemEnd;
		InTask.Pass->Dispatch(InOutContext);
	}

}	// namespace PigeonEngine
