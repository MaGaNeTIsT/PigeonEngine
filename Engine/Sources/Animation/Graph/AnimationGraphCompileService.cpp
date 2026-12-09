#include <Animation/Graph/AnimationGraphCompileService.h>

#include <Animation/Graph/AnimGraph.h>
#include <Animation/Graph/AnimationGraphCompilePlan.h>
#include <Animation/Graph/AnimationStateMachine.h>

#include <thread>
#include <chrono>

namespace PigeonEngine
{

	EAnimGraphCompileService::~EAnimGraphCompileService()
	{
		Shutdown();
	}

	EAnimGraphCompileService& EAnimGraphCompileService::Get()
	{
		static EAnimGraphCompileService Service;
		return Service;
	}

	void EAnimGraphCompileService::Initialize()
	{
		if (bInitialized != FALSE)
		{
			return;
		}
		bInitialized = TRUE;
		bRunning.Store(TRUE);
		Worker.Start([this]() -> void
		{
			WorkerLoop();
		});
	}

	void EAnimGraphCompileService::Shutdown()
	{
		if (bInitialized == FALSE)
		{
			return;
		}
		bRunning.Store(FALSE);
		WorkEvent.Signal();
		Worker.RequestStop();
		Worker.Join();
		{
			EScopedLock Lock(Mutex);
			Queue.Empty();
			Pending.Empty();
			Generations.Empty();
			Results.Empty();
		}
		bInitialized = FALSE;
	}

	void EAnimGraphCompileService::Request(const EAnimGraph* InGraph)
	{
		if ((!InGraph) || (bInitialized == FALSE))
		{
			return;
		}
		{
			EScopedLock Lock(Mutex);
			const FCompileResult* Existing = Results.FindValueAsPtr(InGraph);
			if (Existing && Existing->Plan && Existing->Plan->bValid)
			{
				return;
			}
			for (INT32 Index = 0; Index < Pending.Num(); Index++)
			{
				if (Pending[Index].Graph == InGraph)
				{
					return;
				}
			}
			const UINT64 Generation = NextGeneration++;
			Generations.Add(InGraph, Generation);
			FCompileJob Job;
			Job.Graph = InGraph;
			Job.Generation = Generation;
			Pending.Add(Job);
			Queue.Add(Job);
			IdleEvent.Reset();
		}
		WorkEvent.Signal();
	}

	BOOL32 EAnimGraphCompileService::TryGetPlan(const EAnimGraph* InGraph
		, TSharedPtr<const FAnimGraphCompilePlan>& OutPlan) const
	{
		EScopedLock Lock(Mutex);
		const FCompileResult* Result = Results.FindValueAsPtr(InGraph);
		if ((!Result) || (!Result->Plan))
		{
			return FALSE;
		}
		// A result published for an older generation must not be served to a reused address.
		const UINT64* Generation = Generations.FindValueAsPtr(InGraph);
		if ((!Generation) || (*Generation != Result->Generation))
		{
			return FALSE;
		}
		OutPlan = Result->Plan;
		return TRUE;
	}

	void EAnimGraphCompileService::Flush()
	{
		if (bInitialized == FALSE)
		{
			return;
		}
		// Wait for the worker to finish in-flight work. Pending is cleared only after a result
		// is stored, so an empty list is the authoritative barrier. The old fallback drained
		// the queue on the calling thread and raced the worker for the same jobs.
		for (INT32 WaitIndex = 0; (WaitIndex < 2000) && (bRunning.Load() != FALSE); WaitIndex++)
		{
			{
				EScopedLock Lock(Mutex);
				if (Pending.Num() <= 0)
				{
					return;
				}
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	}

	void EAnimGraphCompileService::Forget(const EAnimGraph* InGraph)
	{
		if (bInitialized == FALSE)
		{
			return;
		}
		EScopedLock Lock(Mutex);
		// Bump the generation even if no result exists: a job already dequeued by the worker
		// must fail its publish check when it finishes.
		Generations.Add(InGraph, NextGeneration++);
		Results.Remove(InGraph);
		for (INT32 Index = Queue.Num() - 1; Index >= 0; Index--)
		{
			if (Queue[Index].Graph == InGraph)
			{
				Queue.RemoveAt(Index);
			}
		}
		for (INT32 Index = Pending.Num() - 1; Index >= 0; Index--)
		{
			if (Pending[Index].Graph == InGraph)
			{
				Pending.RemoveAt(Index);
			}
		}
	}

	void EAnimGraphCompileService::WorkerLoop()
	{
		while (bRunning.Load() != FALSE)
		{
			WorkEvent.WaitAndReset();
			if (bRunning.Load() == FALSE)
			{
				break;
			}
			TArray<FCompileJob> Jobs;
			{
				EScopedLock Lock(Mutex);
				Jobs = Queue;
				Queue.Empty();
			}
			for (INT32 JobIndex = 0; JobIndex < Jobs.Num(); JobIndex++)
			{
				Process(Jobs[JobIndex]);
			}
			BOOL32 bIdle = FALSE;
			{
				EScopedLock Lock(Mutex);
				bIdle = ((Queue.Num() <= 0) ? TRUE : FALSE);
			}
			if (bIdle != FALSE)
			{
				IdleEvent.Signal();
			}
		}
		IdleEvent.Signal();
	}

	void EAnimGraphCompileService::Process(const FCompileJob& InJob)
	{
		// Validate the job under the lock, then compile outside it. The worker used to hold the
		// mutex for the whole build, blocking TryGetPlan/Request/Forget on the game thread.
		{
			EScopedLock Lock(Mutex);
			BOOL32 bStillPending = FALSE;
			for (INT32 Index = 0; Index < Pending.Num(); Index++)
			{
				if ((Pending[Index].Graph == InJob.Graph)
					&& (Pending[Index].Generation == InJob.Generation))
				{
					bStillPending = TRUE;
					break;
				}
			}
			if (bStillPending == FALSE)
			{
				return;
			}
		}

		TSharedPtr<FAnimGraphCompilePlan> Plan = EMemory::MakeShared<FAnimGraphCompilePlan>();
		EString Error;
		if ((!Plan) || (!FAnimGraphCompilePlanBuilder::Build(InJob.Graph, *Plan, Error)))
		{
			if (!Plan)
			{
				Plan = EMemory::MakeShared<FAnimGraphCompilePlan>();
			}
			if (Plan)
			{
				Plan->bValid = FALSE;
				Plan->Error = ((Error.Length() > 0u) ? Error : EString("AnimGraph compile plan failed."));
			}
		}

		EScopedLock Lock(Mutex);
		// A Forget or a newer Request may have replaced the generation while we were building.
		const UINT64* CurrentGeneration = Generations.FindValueAsPtr(InJob.Graph);
		if ((!CurrentGeneration) || (*CurrentGeneration != InJob.Generation))
		{
			return;
		}
		for (INT32 Index = Pending.Num() - 1; Index >= 0; Index--)
		{
			if (Pending[Index].Graph == InJob.Graph)
			{
				Pending.RemoveAt(Index);
			}
		}
		FCompileResult Result;
		Result.Generation = InJob.Generation;
		Result.Plan = Plan;
		Results.Add(InJob.Graph, Result);
	}

}
