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
			if ((Results.ContainsKey(InGraph)) || (Pending.Contains(InGraph)))
			{
				return;
			}
			Pending.Add(InGraph);
			Queue.Add(InGraph);
			IdleEvent.Reset();
		}
		WorkEvent.Signal();
	}

	BOOL32 EAnimGraphCompileService::TryGetPlan(const EAnimGraph* InGraph
		, TSharedPtr<const FAnimGraphCompilePlan>& OutPlan) const
	{
		EScopedLock Lock(Mutex);
		const TSharedPtr<const FAnimGraphCompilePlan>* Result = Results.FindValueAsPtr(InGraph);
		if ((!Result) || (!*Result))
		{
			return FALSE;
		}
		OutPlan = *Result;
		return TRUE;
	}

	void EAnimGraphCompileService::Flush()
	{
		if (bInitialized == FALSE)
		{
			return;
		}
		// IdleEvent is only a wake-up hint; a request can race the worker's idle signal.
		// Pending is the authoritative count and is cleared after the result is stored.
		for (INT32 WaitIndex = 0; WaitIndex < 200; WaitIndex++)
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
		// Deterministic fallback for tests/editor tools: drain anything the worker has not
		// picked up on the calling thread. Production requests normally finish long before.
		TArray<const EAnimGraph*> Jobs;
		{
			EScopedLock Lock(Mutex);
			Jobs = Queue;
			Queue.Empty();
		}
		for (INT32 JobIndex = 0; JobIndex < Jobs.Num(); JobIndex++)
		{
			Process(Jobs[JobIndex]);
		}
	}

	void EAnimGraphCompileService::Forget(const EAnimGraph* InGraph)
	{
		if (bInitialized == FALSE)
		{
			return;
		}
		EScopedLock Lock(Mutex);
		Results.Remove(InGraph);
		Pending.Remove(InGraph);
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
			TArray<const EAnimGraph*> Jobs;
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

	void EAnimGraphCompileService::Process(const EAnimGraph* InGraph)
	{
		// Build under the lock: a graph can be destroyed while its job is already dequeued,
		// and Forget() must wait until any in-flight read of that graph finishes. If Forget
		// won the race, Pending no longer contains the graph and the job is dropped.
		EScopedLock Lock(Mutex);
		if (!Pending.Contains(InGraph))
		{
			return;
		}
		TSharedPtr<FAnimGraphCompilePlan> Plan = EMemory::MakeShared<FAnimGraphCompilePlan>();
		EString Error;
		if ((!Plan) || (!FAnimGraphCompilePlanBuilder::Build(InGraph, *Plan, Error)))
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
		Results.Add(InGraph, Plan);
		Pending.Remove(InGraph);
	}

}
