#pragma once

#include <CoreMinimal.h>
#include <Animation/Core/AnimEvaluation.h>
#include <Animation/Core/AnimationTypes.h>

#ifndef ENGINE_ANIM_PARALLEL_EVALUATION
#define ENGINE_ANIM_PARALLEL_EVALUATION 0
#endif

namespace PigeonEngine
{

	class EAnimInstance;
	class ESkeleton;
	class ESkeletonBoneMemoryPool;

	/*
	* Optional worker pool for the const pose stage. Advance stays on the game thread; a job
	* captures the advance snapshot and evaluates into the component's bone pool on a worker.
	* WaitAll runs on the game thread, then invokes each job's completion callback in submission
	* order so CommitSideEffects and render-state updates stay game-thread work. Disabled by
	* default (ENGINE_ANIM_PARALLEL_EVALUATION = 0, overridden by PIGEON_ANIM_PARALLEL).
	*
	* Thread contract: Submit, WaitAll, WaitForWorkers and Cancel are game-thread entry points.
	* Completion callbacks run after the batch has been detached from the scheduler's active
	* lists, so a callback may re-enter WaitAll/WaitForWorkers/Cancel safely; a nested WaitAll
	* only drains workers and leaves newly submitted jobs for the next top-level WaitAll.
	*/
	class FAnimationEvaluationScheduler
	{
	public:
		typedef void (*FCommitCallback)(void* InContext, EAnimInstance* InInstance
			, const FAnimAdvanceResult& InAdvance, const FAnimRootMotionDelta& InRootMotion, BOOL32 bEvaluated);

		static FAnimationEvaluationScheduler& Get();

		void SetEnabled(BOOL32 InIsEnabled);
		PE_NODISCARD BOOL32 IsEnabled() const;
		BOOL32 Submit(EAnimInstance* InInstance, const ESkeleton* InSkeleton
			, const FAnimAdvanceResult& InAdvance, ESkeletonBoneMemoryPool* InOutBonePool
			, FCommitCallback InCommitCallback, void* InContext);
		// Waits for every in-flight worker without invoking completion callbacks.
		void WaitForWorkers();
		// Waits for the instance's worker and removes or cancels its pending commit so the caller
		// may safely destroy the instance and its bone pool.
		void Cancel(EAnimInstance* InInstance);
		void WaitAll();
		void Shutdown();

	private:
		FAnimationEvaluationScheduler();
		~FAnimationEvaluationScheduler();
		FAnimationEvaluationScheduler(const FAnimationEvaluationScheduler&) = delete;
		FAnimationEvaluationScheduler& operator=(const FAnimationEvaluationScheduler&) = delete;

	private:
		struct FImpl;
		TUniquePtr<FImpl> Impl;
	};

}
