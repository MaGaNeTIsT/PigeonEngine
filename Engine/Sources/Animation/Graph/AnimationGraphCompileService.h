#pragma once

#include <CoreMinimal.h>
#include <Base/DataStructure/Container/Map.h>
#include <MultiThread/Event.h>
#include <MultiThread/Mutex.h>
#include <MultiThread/Thread.h>

namespace PigeonEngine
{

	class EAnimGraph;
	struct FAnimGraphCompilePlan;

	/*
	* Off-game-thread graph precompile/validation cache.
	*
	* The worker only reads the already parsed EAnimGraph asset and builds an immutable
	* FAnimGraphCompilePlan: flattened inline SubGraphs, input plan indices, parameter scopes
	* and curve bindings. External SubGraphs stay placeholders. Asset loading, skeleton
	* binding, pose allocation and node Configure stay on the game thread, where
	* FAnimGraphRuntime::CompilePlan consumes the plan.
	*/
	class EAnimGraphCompileService
	{
	public:
		static EAnimGraphCompileService& Get();

		void Initialize();
		void Shutdown();
		void Request(const EAnimGraph* InGraph);
		PE_NODISCARD BOOL32 TryGetPlan(const EAnimGraph* InGraph
			, TSharedPtr<const FAnimGraphCompilePlan>& OutPlan) const;
		// Game-thread barrier: blocks until every queued job has been processed.
		void Flush();
		// Removes the graph's cached work and blocks until no worker can still read the graph,
		// so the caller may safely mutate or destroy it after this returns.
		void Forget(const EAnimGraph* InGraph);

	private:
		// A job carries the graph generation that requested it. An address reused by a new
		// graph gets a new generation, so an in-flight plan can never be published to it (ABA).
		struct FCompileJob
		{
			const EAnimGraph*	Graph = nullptr;
			UINT64				Generation = 0u;
		};
		struct FCompileResult
		{
			UINT64							Generation = 0u;
			TSharedPtr<const FAnimGraphCompilePlan>	Plan;
		};

	private:
		EAnimGraphCompileService() = default;
		~EAnimGraphCompileService();
		void WorkerLoop();
		void Process(const FCompileJob& InJob);

	private:
		EThread			Worker;
		EEvent			WorkEvent;
		EEvent			IdleEvent{ TRUE };
		// Signaled whenever Process() clears InFlightGraph so Forget() can wait for a safe
		// handoff without polling.
		EEvent			InFlightEvent;
		mutable EMutex	Mutex;
		TArray<FCompileJob>	Queue;
		TArray<FCompileJob>	Pending;
		TMap<const EAnimGraph*, UINT64>		Generations;
		TMap<const EAnimGraph*, FCompileResult>	Results;
		UINT64			NextGeneration = 1u;
		TArray<const EAnimGraph*> RetainedGraphs;
		const EAnimGraph* InFlightGraph = nullptr;
		BOOL32			bInitialized = FALSE;
		TAtomic<BOOL32>	bRunning{ FALSE };
	};

}

