#include <Animation/Runtime/AnimationEvaluationScheduler.h>

#include <Animation/Runtime/AnimInstance.h>
#include <Development/Profiler.h>

#include <MultiThread/Thread.h>
#include <MultiThread/Event.h>
#include <MultiThread/Mutex.h>
#include <MultiThread/Atomic.h>

#include <atomic>
#include <cstdlib>

namespace PigeonEngine
{

	namespace
	{
		class FAnimWorkerQueue final
		{
		public:
			static constexpr INT32 Capacity = 256;

			FAnimWorkerQueue()
			{
				Slots.SetNum(Capacity);
			}

			BOOL32 Push(INT32 InJobIndex)
			{
				EScopedLock Lock(Mutex);
				if (Count >= Capacity)
				{
					return FALSE;
				}
				Slots[Tail] = InJobIndex;
				Tail = (Tail + 1) % Capacity;
				Count += 1;
				Event.Signal();
				return TRUE;
			}

			BOOL32 Pop(INT32& OutJobIndex)
			{
				{
					EScopedLock Lock(Mutex);
					if (Count <= 0)
					{
						return FALSE;
					}
					OutJobIndex = Slots[Head];
					Head = (Head + 1) % Capacity;
					Count -= 1;
				}
				return TRUE;
			}

			PE_NODISCARD BOOL32 IsEmpty() const
			{
				EScopedLock Lock(Mutex);
				return (Count <= 0) ? TRUE : FALSE;
			}

			void WaitAndReset()
			{
				Event.WaitAndReset();
			}

			void WakeAll()
			{
				Event.SignalAll();
			}

		private:
			TArray<INT32>	Slots;
			INT32			Head = 0;
			INT32			Tail = 0;
			INT32			Count = 0;
			mutable EMutex	Mutex;
			EEvent			Event;
		};

		struct FAnimEvaluationWorker
		{
			TUniquePtr<FAnimWorkerQueue>	Queue;
			TUniquePtr<EThread>			Thread;
		};
	}

	struct FAnimationEvaluationScheduler::FImpl
	{
	public:
		struct FJob
		{
			EAnimInstance*					Instance = nullptr;
			const ESkeleton*				Skeleton = nullptr;
			FAnimAdvanceResult				Advance;
			ESkeletonBoneMemoryPool*		BonePool = nullptr;
			FAnimRootMotionDelta			RootMotion;
			FCommitCallback					CommitCallback = nullptr;
			void*							Context = nullptr;
			BOOL32							bSuccess = FALSE;
			BOOL32							bCancelled = FALSE;
		};

		static constexpr INT32 JobCapacity = 2048;

		FImpl()
		{
			BOOL32 bInitialEnabled = (ENGINE_ANIM_PARALLEL_EVALUATION != 0) ? TRUE : FALSE;
			char* Value = nullptr;
			size_t ValueLength = 0u;
			if ((_dupenv_s(&Value, &ValueLength, PE_TEXT("PIGEON_ANIM_PARALLEL")) == 0) && (Value))
			{
				bInitialEnabled = ((Value[0] == '1') ? TRUE : FALSE);
				std::free(Value);
			}
			Enabled.Store(bInitialEnabled);
			Pending.Store(0);
			NextWorker.Store(0);
		}

		void Start()
		{
			if (bStarted != FALSE)
			{
				return;
			}
			const UINT32 HardwareNum = EThread::GetHardwareThreadNum();
			const INT32 SuggestedNum = ((HardwareNum > 1u) ? static_cast<INT32>(HardwareNum - 1u) : 1);
			const INT32 WorkerNum = EMath::Clamp(SuggestedNum, 1, 4);
			Jobs.SetNum(JobCapacity);
			FreeJobs.Reserve(JobCapacity);
			for (INT32 Index = JobCapacity - 1; Index >= 0; Index--)
			{
				FreeJobs.Add(Index);
			}
			ActiveJobs.Reserve(JobCapacity);
			Workers.Reserve(WorkerNum);
			for (INT32 Index = 0; Index < WorkerNum; Index++)
			{
				TUniquePtr<FAnimEvaluationWorker> Worker = EMemory::MakeUnique<FAnimEvaluationWorker>();
				if (!Worker)
				{
					continue;
				}
				Worker->Queue = EMemory::MakeUnique<FAnimWorkerQueue>();
				Worker->Thread = EMemory::MakeUnique<EThread>(EString(PE_TEXT("AnimEvaluationWorker")));
				FAnimEvaluationWorker* RawWorker = Worker.get();
				Worker->Thread->Start([this, RawWorker]() -> void
				{
					WorkerLoop(RawWorker);
				});
				Workers.Add(static_cast<TUniquePtr<FAnimEvaluationWorker>&&>(Worker));
			}
			bStarted = (Workers.Num() > 0) ? TRUE : FALSE;
		}

		void Shutdown()
		{
			// Teardown must not dispatch gameplay callbacks against objects that may already
			// be gone; drain the workers and drop the unfinished jobs instead.
			WaitForWorkers();
			for (INT32 Index = 0; Index < Workers.Num(); Index++)
			{
				if ((Workers[Index]) && (Workers[Index]->Thread))
				{
					Workers[Index]->Thread->RequestStop();
					Workers[Index]->Queue->WakeAll();
					Workers[Index]->Thread->Join();
				}
			}
			Workers.Empty();
			FreeJobs.Empty();
			ActiveJobs.Empty();
			DispatchingJobs.Empty();
			Jobs.Empty();
			bDispatching = FALSE;
			bStarted = FALSE;
		}

		void WorkerLoop(FAnimEvaluationWorker* InWorker)
		{
			while (TRUE)
			{
				INT32 JobIndex = -1;
				if (InWorker->Queue->Pop(JobIndex) != FALSE)
				{
					RunJob(JobIndex);
					continue;
				}
				if (InWorker->Thread->IsStopRequested() != FALSE)
				{
					if (InWorker->Queue->IsEmpty() != FALSE)
					{
						return;
					}
					continue;
				}
				InWorker->Queue->WaitAndReset();
			}
		}

		void RunJob(INT32 InJobIndex)
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_WORKER);
			FJob& Job = Jobs[InJobIndex];
			FAnimRootMotionDelta Delta;
			const BOOL32 bEvaluated = ((Job.Instance) && (Job.BonePool))
				? Job.Instance->EvaluatePose(Job.Advance, Job.Skeleton, *Job.BonePool, Delta) : FALSE;
			Job.RootMotion = Delta;
			Job.bSuccess = bEvaluated;
			const INT32 Remaining = Pending.FetchSub(1, std::memory_order_acq_rel) - 1;
			if (Remaining <= 0)
			{
				DoneEvent.Signal();
			}
		}

		BOOL32 Submit(EAnimInstance* InInstance, const ESkeleton* InSkeleton
			, const FAnimAdvanceResult& InAdvance, ESkeletonBoneMemoryPool* InOutBonePool
			, FCommitCallback InCommitCallback, void* InContext)
		{
			if ((Enabled.Load() == 0) || (!InInstance) || (!InOutBonePool))
			{
				return FALSE;
			}
			Start();
			if ((bStarted == FALSE) || (FreeJobs.Num() <= 0) || (Workers.Num() <= 0))
			{
				return FALSE;
			}
			const INT32 JobIndex = FreeJobs[FreeJobs.Num() - 1];
			FreeJobs.Pop();
			FJob& Job = Jobs[JobIndex];
			Job.Instance = InInstance;
			Job.Skeleton = InSkeleton;
			Job.Advance = InAdvance;
			Job.BonePool = InOutBonePool;
			Job.RootMotion = FAnimRootMotionDelta();
			Job.CommitCallback = InCommitCallback;
			Job.Context = InContext;
			Job.bSuccess = FALSE;
			Job.bCancelled = FALSE;
			ActiveJobs.Add(JobIndex);
			Pending.FetchAdd(1);
			const INT32 WorkerIndex = NextWorker.FetchAdd(1) % Workers.Num();
			if (!Workers[WorkerIndex]->Queue->Push(JobIndex))
			{
				Pending.FetchSub(1);
				ActiveJobs.Pop();
				Jobs[JobIndex] = FJob();
				FreeJobs.Add(JobIndex);
				return FALSE;
			}
			return TRUE;
		}

		void WaitForWorkers()
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_WAIT);
			while (TRUE)
			{
				// Reset before re-checking Pending: a previous batch may have left the manual
				// reset event signaled, and the worker signals only after Pending hits zero.
				DoneEvent.Reset();
				if (Pending.Load(std::memory_order_acquire) <= 0)
				{
					return;
				}
				DoneEvent.Wait();
			}
		}

		void Cancel(EAnimInstance* InInstance)
		{
			if (!InInstance)
			{
				return;
			}
			BOOL32 bHasActiveJob = FALSE;
			for (INT32 ActiveIndex = 0; ActiveIndex < ActiveJobs.Num(); ActiveIndex++)
			{
				if (Jobs[ActiveJobs[ActiveIndex]].Instance == InInstance)
				{
					bHasActiveJob = TRUE;
					break;
				}
			}
			if (bHasActiveJob != FALSE)
			{
				// A worker may still be writing into the instance's bone pool.
				WaitForWorkers();
				for (INT32 ActiveIndex = ActiveJobs.Num() - 1; ActiveIndex >= 0; ActiveIndex--)
				{
					const INT32 JobIndex = ActiveJobs[ActiveIndex];
					if (Jobs[JobIndex].Instance != InInstance)
					{
						continue;
					}
					Jobs[JobIndex] = FJob();
					FreeJobs.Add(JobIndex);
					ActiveJobs.RemoveAt(ActiveIndex);
				}
			}
			for (INT32 Index = 0; Index < DispatchingJobs.Num(); Index++)
			{
				if (DispatchingJobs[Index].Instance != InInstance)
				{
					continue;
				}
				// The job's worker is already done during dispatch; only suppress its callback.
				DispatchingJobs[Index].bCancelled = TRUE;
				DispatchingJobs[Index].Instance = nullptr;
				DispatchingJobs[Index].Context = nullptr;
				DispatchingJobs[Index].CommitCallback = nullptr;
			}
		}

		void WaitAll()
		{
			if (bDispatching != FALSE)
			{
				// Re-entered from a completion callback: drain new worker work, but leave new
				// jobs for the next top-level WaitAll so callbacks never commit recursively.
				WaitForWorkers();
				return;
			}
			if (ActiveJobs.Num() <= 0)
			{
				return;
			}
			WaitForWorkers();

			// Detach the whole batch before invoking callbacks so re-entrant WaitAll/Cancel and
			// callbacks that destroy another component never see partially consumed job slots.
			DispatchingJobs.SetNum(0);
			DispatchingJobs.Reserve(ActiveJobs.Num());
			for (INT32 Index = 0; Index < ActiveJobs.Num(); Index++)
			{
				const INT32 JobIndex = ActiveJobs[Index];
				DispatchingJobs.Add(Jobs[JobIndex]);
				Jobs[JobIndex] = FJob();
				FreeJobs.Add(JobIndex);
			}
			ActiveJobs.Empty();
			bDispatching = TRUE;
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_COMMIT);
				for (INT32 Index = 0; Index < DispatchingJobs.Num(); Index++)
				{
					FJob Job = DispatchingJobs[Index];
					DispatchingJobs[Index] = FJob();
					if ((Job.bCancelled != FALSE) || (!Job.CommitCallback))
					{
						continue;
					}
					Job.CommitCallback(Job.Context, Job.Instance, Job.Advance, Job.RootMotion
						, Job.bSuccess);
				}
			}
			DispatchingJobs.Empty();
			bDispatching = FALSE;
		}

		BOOL32 bStarted = FALSE;
		BOOL32 bDispatching = FALSE;
		TAtomic<BOOL32> Enabled;
		TAtomic<INT32> Pending;
		TAtomic<INT32> NextWorker;
		TArray<FJob> Jobs;
		TArray<INT32> FreeJobs;
		TArray<INT32> ActiveJobs;
		TArray<FJob> DispatchingJobs;
		TArray<TUniquePtr<FAnimEvaluationWorker>> Workers;
		EEvent DoneEvent;
	};

	FAnimationEvaluationScheduler::FAnimationEvaluationScheduler()
		: Impl(EMemory::MakeUnique<FImpl>())
	{
	}

	FAnimationEvaluationScheduler::~FAnimationEvaluationScheduler()
	{
		if (Impl)
		{
			Impl->Shutdown();
		}
	}

	FAnimationEvaluationScheduler& FAnimationEvaluationScheduler::Get()
	{
		static FAnimationEvaluationScheduler Instance;
		return Instance;
	}

	void FAnimationEvaluationScheduler::SetEnabled(BOOL32 InIsEnabled)
	{
		if (!Impl)
		{
			return;
		}
		if (InIsEnabled != FALSE)
		{
			Impl->Enabled.Store(TRUE);
			Impl->Start();
		}
		else
		{
			Impl->WaitAll();
			Impl->Enabled.Store(FALSE);
		}
	}

	BOOL32 FAnimationEvaluationScheduler::IsEnabled() const
	{
		return ((Impl) && (Impl->Enabled.Load() != 0)) ? TRUE : FALSE;
	}

	BOOL32 FAnimationEvaluationScheduler::Submit(EAnimInstance* InInstance, const ESkeleton* InSkeleton
		, const FAnimAdvanceResult& InAdvance, ESkeletonBoneMemoryPool* InOutBonePool
		, FCommitCallback InCommitCallback, void* InContext)
	{
		return ((Impl) ? Impl->Submit(InInstance, InSkeleton, InAdvance, InOutBonePool
			, InCommitCallback, InContext) : FALSE);
	}

	void FAnimationEvaluationScheduler::WaitForWorkers()
	{
		if (Impl)
		{
			Impl->WaitForWorkers();
		}
	}

	void FAnimationEvaluationScheduler::Cancel(EAnimInstance* InInstance)
	{
		if (Impl)
		{
			Impl->Cancel(InInstance);
		}
	}

	void FAnimationEvaluationScheduler::WaitAll()
	{
		if (Impl)
		{
			Impl->WaitAll();
		}
	}

	void FAnimationEvaluationScheduler::Shutdown()
	{
		if (Impl)
		{
			Impl->Shutdown();
		}
	}

}
