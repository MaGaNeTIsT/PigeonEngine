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
		// Test/debug barrier: waits until every queued job has been processed.
		void Flush();
		void Forget(const EAnimGraph* InGraph);

	private:
		EAnimGraphCompileService() = default;
		~EAnimGraphCompileService();
		void WorkerLoop();
		void Process(const EAnimGraph* InGraph);

	private:
		EThread			Worker;
		EEvent			WorkEvent;
		EEvent			IdleEvent{ TRUE };
		mutable EMutex	Mutex;
		TArray<const EAnimGraph*>			Queue;
		TArray<const EAnimGraph*>			Pending;
		TMap<const EAnimGraph*, TSharedPtr<const FAnimGraphCompilePlan>> Results;
		BOOL32			bInitialized = FALSE;
		TAtomic<BOOL32>	bRunning{ FALSE };
	};

}

