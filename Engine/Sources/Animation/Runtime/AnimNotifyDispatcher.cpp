#include <Animation/Runtime/AnimNotifyDispatcher.h>

#include <Animation/Runtime/AnimInstance.h>
#include <Animation/Runtime/AnimationMontage.h>
#include <Animation/Graph/AnimationGraphRuntime.h>

namespace PigeonEngine
{
	namespace
	{
		struct FQueuedNotifyDispatch
		{
			FAnimNotifyEvent	Event;
			EAnimNotifyPhase	Phase = EAnimNotifyPhase::Instant;
		};

		/*
		* Fires every instant event in InNotifies whose authored time lies in the interval the
		* player just crossed. Clip notifies and montage section notifies share this path, so the
		* timing policy (including forward and reverse REPEAT wraps) is identical for both.
		*/
		void DispatchNotifyEventList(EAnimInstance& InInstance, const TArray<FAnimNotifyEvent>& InNotifies
			, FLOAT InPreviousTime, FLOAT InCurrentTime, FLOAT InDurationSeconds, BOOL32 bInLooped
			, BOOL32 bInReverse)
		{
			TArray<FAnimNotifyEvent> EventsToFire;
			for (INT32 NotifyIndex = 0; NotifyIndex < InNotifies.Num(); NotifyIndex++)
			{
				const FAnimNotifyEvent& Notify = InNotifies[NotifyIndex];
				if (Notify.bIsState)
				{
					continue;
				}
				const FLOAT NotifyTime = EMath::Clamp(Notify.Time, 0.0f, InDurationSeconds);
				BOOL32 bFire = FALSE;
				if (bInLooped)
				{
					if (bInReverse)
					{
						// Reverse REPEAT crossed 0: first segment is [0, PreviousTime), second is
						// [CurrentTime, Duration].
						bFire = (((NotifyTime < InPreviousTime) && (NotifyTime >= 0.0f))
							|| ((NotifyTime <= InDurationSeconds) && (NotifyTime >= InCurrentTime))) ? TRUE : FALSE;
					}
					else
					{
						// Forward REPEAT crossed the end: first segment is (PreviousTime, Duration],
						// second is [0, CurrentTime]. Including 0 fires an event at 0 once per loop.
						bFire = (((NotifyTime > InPreviousTime) && (NotifyTime <= InDurationSeconds))
							|| ((NotifyTime >= 0.0f) && (NotifyTime <= InCurrentTime))) ? TRUE : FALSE;
					}
				}
				else if (InCurrentTime >= InPreviousTime)
				{
					bFire = ((NotifyTime > InPreviousTime) && (NotifyTime <= InCurrentTime)) ? TRUE : FALSE;
				}
				else
				{
					bFire = ((NotifyTime < InPreviousTime) && (NotifyTime >= InCurrentTime)) ? TRUE : FALSE;
				}

				if (bFire)
				{
					EventsToFire.Add(Notify);
				}
			}

			for (INT32 FireIndex = 0; FireIndex < EventsToFire.Num(); FireIndex++)
			{
				const FAnimNotifyEvent& Notify = EventsToFire[FireIndex];
				if (Notify.CachedNotify)
				{
					Notify.CachedNotify->Notify(InInstance, Notify);
				}
				InInstance.OnAnimNotify.Broadcast(Notify, EAnimNotifyPhase::Instant);
			}
		}
	}

	void FAnimNotifyDispatcher::DispatchNotifies(EAnimInstance& InAnimInstance
		, const EAnimationClipPlayer& InPlayer)
	{
		const ESkeletonAnimationClip* Clip = InPlayer.GetClip();
		if (!Clip)
		{
			return;
		}
		const BOOL32 bReverse = ((InPlayer.GetPlayRate() < 0.0f) ? TRUE : FALSE);
		DispatchNotifyEventList(InAnimInstance, Clip->Notifies
			, InPlayer.GetPreviousPositionSeconds(), InPlayer.GetPositionSeconds()
			, InPlayer.GetClipDurationSeconds(), InPlayer.HasLoopedLastAdvance(), bReverse);
	}

	void FAnimNotifyDispatcher::DispatchMontageSectionNotifies(EAnimInstance& InAnimInstance
		, EAnimMontageInstance& InInstance)
	{
		const EAnimMontageSection* Section = InInstance.GetCurrentSection();
		if ((!Section) || (Section->Notifies.Num() <= 0))
		{
			return;
		}
		const EAnimationClipPlayer& Player = InInstance.GetClipPlayer();
		const BOOL32 bReverse = ((Player.GetPlayRate() < 0.0f) ? TRUE : FALSE);
		DispatchNotifyEventList(InAnimInstance, Section->Notifies
			, Player.GetPreviousPositionSeconds(), Player.GetPositionSeconds()
			, Player.GetClipDurationSeconds(), Player.HasLoopedLastAdvance(), bReverse);
	}

	void FAnimNotifyDispatcher::DispatchGraphNotifies(EAnimInstance& InAnimInstance
		, FAnimGraphRuntime& InGraphRuntime, UINT32 InGraphGeneration, FLOAT InDeltaSeconds)
	{
		const UINT32 InitialGeneration = InGraphGeneration;
		TArray<FAnimNotifyPlayerRef> Refs;
		InGraphRuntime.GetNotifyPlayerRefs(Refs, 1.0f);
		TArray<const EAnimationClipPlayer*> Players;
		for (INT32 RefIndex = 0; RefIndex < Refs.Num(); RefIndex++)
		{
			const FAnimNotifyPlayerRef& Ref = Refs[RefIndex];
			if ((Ref.Player) && (Ref.Weight > 0.01f) && (!Players.Contains(Ref.Player)))
			{
				Players.Add(Ref.Player);
			}
		}

		// A rebuilt graph retires its old players. End their state windows instead of leaving
		// them in the map forever; Remove is safe for a key that is already gone.
		TArray<const EAnimationClipPlayer*> CachedPlayers;
		GraphNotifyStates.GenerateKeyArray(CachedPlayers);
		for (INT32 PlayerIndex = 0; PlayerIndex < CachedPlayers.Num(); PlayerIndex++)
		{
			const EAnimationClipPlayer* Player = CachedPlayers[PlayerIndex];
			if (Players.Contains(Player))
			{
				continue;
			}
			TArray<FActiveAnimNotifyState> RemovedStates;
			if (TArray<FActiveAnimNotifyState>* States = GraphNotifyStates.FindValueAsPtr(Player))
			{
				RemovedStates = static_cast<TArray<FActiveAnimNotifyState>&&>(*States);
			}
			GraphNotifyStates.Remove(Player);
			if (RemovedStates.Num() > 0)
			{
				EndNotifyStates(InAnimInstance, RemovedStates);
				if (InGraphGeneration != InitialGeneration)
				{
					return;
				}
			}
		}

		for (INT32 PlayerIndex = 0; PlayerIndex < Players.Num(); PlayerIndex++)
		{
			if (InGraphGeneration != InitialGeneration)
			{
				return;
			}
			const EAnimationClipPlayer* Player = Players[PlayerIndex];
			const ESkeletonAnimationClip* Clip = (Player ? Player->GetClip() : nullptr);
			if (!Clip)
			{
				continue;
			}
			TArray<FActiveAnimNotifyState>* States = GraphNotifyStates.FindValueAsPtr(Player);
			if (!States)
			{
				TArray<FActiveAnimNotifyState> NewStates;
				GraphNotifyStates.Add(Player, NewStates);
				States = GraphNotifyStates.FindValueAsPtr(Player);
			}
			if (!States)
			{
				continue;
			}
			UpdateNotifyStates(InAnimInstance, *States, Clip->Notifies, *Player, TRUE, InDeltaSeconds);
			if (InGraphGeneration != InitialGeneration)
			{
				return;
			}
			DispatchNotifies(InAnimInstance, *Player);
		}
	}

	void FAnimNotifyDispatcher::ClearGraphNotifyStates(EAnimInstance& InAnimInstance)
	{
		TArray<const EAnimationClipPlayer*> Players;
		GraphNotifyStates.GenerateKeyArray(Players);
		TArray<FActiveAnimNotifyState> EndingStates;
		for (INT32 PlayerIndex = 0; PlayerIndex < Players.Num(); PlayerIndex++)
		{
			if (TArray<FActiveAnimNotifyState>* States = GraphNotifyStates.FindValueAsPtr(Players[PlayerIndex]))
			{
				for (INT32 StateIndex = 0; StateIndex < States->Num(); StateIndex++)
				{
					EndingStates.Add((*States)[StateIndex]);
				}
			}
		}
		GraphNotifyStates.Empty();
		EndNotifyStates(InAnimInstance, EndingStates);
	}

	void FAnimNotifyDispatcher::UpdateNotifyStates(EAnimInstance& InAnimInstance
		, TArray<FActiveAnimNotifyState>& InOutActive
		, const TArray<FAnimNotifyEvent>& InNotifies, const EAnimationClipPlayer& InPlayer
		, BOOL32 bInAdvanced, FLOAT InDeltaSeconds, BOOL32 bInAllowOpenNew)
	{
		if (!bInAdvanced)
		{
			return;
		}

		const FLOAT PreviousTime = InPlayer.GetPreviousPositionSeconds();
		const FLOAT CurrentTime = InPlayer.GetPositionSeconds();
		const FLOAT DurationSeconds = InPlayer.GetClipDurationSeconds();
		const BOOL32 bLooped = InPlayer.HasLoopedLastAdvance();
		const BOOL32 bReverse = ((InPlayer.GetPlayRate() < 0.0f) ? TRUE : FALSE);

		// Mutate InOutActive completely before invoking any gameplay callback so re-entrant
		// Play/Stop/Montage changes cannot recurse, double-end or invalidate InOutActive.
		TArray<FQueuedNotifyDispatch> QueuedDispatches;

		// Open windows the playhead entered this frame. Checking the swept interval, not
		// only the current position, keeps a short window from disappearing when a long
		// frame (or the first frame after an import stall) jumps over it. A window that was
		// both entered and left in this frame still receives Begin, Tick and End.
		if (bInAllowOpenNew)
		{
			for (INT32 NotifyIndex = 0; NotifyIndex < InNotifies.Num(); NotifyIndex++)
			{
				const FAnimNotifyEvent& Event = InNotifies[NotifyIndex];
				if (!Event.bIsState)
				{
					continue;
				}
				BOOL32 bAlreadyActive = FALSE;
				for (INT32 ActiveIndex = 0; ActiveIndex < InOutActive.Num(); ActiveIndex++)
				{
					// Identity only: the source pointer may already be dangling after an asset edit.
					if (InOutActive[ActiveIndex].SourceEvent == &Event)
					{
						bAlreadyActive = TRUE;
						break;
					}
				}
				if (bAlreadyActive)
				{
					continue;
				}

				const FLOAT StateEndTime = Event.Time + EMath::Max(Event.StateDuration, 0.001f);
				const BOOL32 bInside = ((CurrentTime >= Event.Time) && (CurrentTime < StateEndTime)) ? TRUE : FALSE;
				BOOL32 bEntered = FALSE;
				if (bLooped)
				{
					if (bReverse)
					{
						// Reverse REPEAT crossed 0: covered [0, PreviousTime] and [CurrentTime, Duration].
						const BOOL32 bOverlapsHead = (((StateEndTime > CurrentTime) && (Event.Time <= DurationSeconds)) ? TRUE : FALSE);
						const BOOL32 bOverlapsTail = (((StateEndTime > 0.0f) && (Event.Time <= PreviousTime)) ? TRUE : FALSE);
						bEntered = ((bOverlapsHead || bOverlapsTail) ? TRUE : FALSE);
					}
					else
					{
						// Forward REPEAT crossed the end: covered [PreviousTime, Duration] and [0, CurrentTime].
						const BOOL32 bOverlapsTail = (((StateEndTime > PreviousTime) && (Event.Time <= DurationSeconds)) ? TRUE : FALSE);
						const BOOL32 bOverlapsHead = (((StateEndTime > 0.0f) && (Event.Time <= CurrentTime)) ? TRUE : FALSE);
						bEntered = ((bOverlapsTail || bOverlapsHead) ? TRUE : FALSE);
					}
				}
				else
				{
					const FLOAT SweptMin = EMath::Min(PreviousTime, CurrentTime);
					const FLOAT SweptMax = EMath::Max(PreviousTime, CurrentTime);
					bEntered = (((SweptMax >= Event.Time) && (SweptMin < StateEndTime)) ? TRUE : FALSE);
				}
				if ((!bInside) && (!bEntered))
				{
					continue;
				}

				FQueuedNotifyDispatch& BeginDispatch = QueuedDispatches.AddDefaultGetRef();
				BeginDispatch.Event = Event;
				BeginDispatch.Phase = EAnimNotifyPhase::StateBegin;
				if (bInside)
				{
					// The active loop below queues the first Tick, so Begin and Tick still
					// happen on the same frame without ticking twice.
					FActiveAnimNotifyState& ActiveState = InOutActive.AddDefaultGetRef();
					ActiveState.SourceEvent = &Event;
					ActiveState.Event = Event;
				}
				else
				{
					// The playhead crossed the whole window in one frame.
					FQueuedNotifyDispatch& TickDispatch = QueuedDispatches.AddDefaultGetRef();
					TickDispatch.Event = Event;
					TickDispatch.Phase = EAnimNotifyPhase::StateTick;
					FQueuedNotifyDispatch& EndDispatch = QueuedDispatches.AddDefaultGetRef();
					EndDispatch.Event = Event;
					EndDispatch.Phase = EAnimNotifyPhase::StateEnd;
				}
			}
		}

		// Tick the windows still open, and close the ones the playhead has left. Iterating
		// backwards makes removal safe.
		for (INT32 ActiveIndex = InOutActive.Num() - 1; ActiveIndex >= 0; ActiveIndex--)
		{
			const FAnimNotifyEvent Event = InOutActive[ActiveIndex].Event;
			const FLOAT StateEndTime = Event.Time + EMath::Max(Event.StateDuration, 0.001f);
			const BOOL32 bInside = ((CurrentTime >= Event.Time) && (CurrentTime < StateEndTime)) ? TRUE : FALSE;
			if (!bInside)
			{
				InOutActive.RemoveAt(ActiveIndex);
				FQueuedNotifyDispatch& EndDispatch = QueuedDispatches.AddDefaultGetRef();
				EndDispatch.Event = Event;
				EndDispatch.Phase = EAnimNotifyPhase::StateEnd;
			}
			else
			{
				FQueuedNotifyDispatch& TickDispatch = QueuedDispatches.AddDefaultGetRef();
				TickDispatch.Event = Event;
				TickDispatch.Phase = EAnimNotifyPhase::StateTick;
			}
		}

		// A one-shot clip that reached its end must not leave a hit window open forever.
		if (InPlayer.HasFinished())
		{
			for (INT32 ActiveIndex = 0; ActiveIndex < InOutActive.Num(); ActiveIndex++)
			{
				FQueuedNotifyDispatch& EndDispatch = QueuedDispatches.AddDefaultGetRef();
				EndDispatch.Event = InOutActive[ActiveIndex].Event;
				EndDispatch.Phase = EAnimNotifyPhase::StateEnd;
			}
			InOutActive.Empty();
		}

		for (INT32 DispatchIndex = 0; DispatchIndex < QueuedDispatches.Num(); DispatchIndex++)
		{
			const FQueuedNotifyDispatch& Dispatch = QueuedDispatches[DispatchIndex];
			if (Dispatch.Event.CachedNotify)
			{
				switch (Dispatch.Phase)
				{
				case EAnimNotifyPhase::StateBegin:
					Dispatch.Event.CachedNotify->NotifyBegin(InAnimInstance, Dispatch.Event);
					break;
				case EAnimNotifyPhase::StateTick:
					Dispatch.Event.CachedNotify->NotifyTick(InAnimInstance, Dispatch.Event, InDeltaSeconds);
					break;
				case EAnimNotifyPhase::StateEnd:
					Dispatch.Event.CachedNotify->NotifyEnd(InAnimInstance, Dispatch.Event);
					break;
				case EAnimNotifyPhase::Instant:
				default:
					Dispatch.Event.CachedNotify->Notify(InAnimInstance, Dispatch.Event);
					break;
				}
			}
			InAnimInstance.OnAnimNotify.Broadcast(Dispatch.Event, Dispatch.Phase);
		}
	}

	void FAnimNotifyDispatcher::EndNotifyStates(EAnimInstance& InAnimInstance
		, TArray<FActiveAnimNotifyState>& InOutActive)
	{
		if (InOutActive.Num() <= 0)
		{
			return;
		}
		// Move out and empty before firing callbacks so a re-entrant Stop/Play cannot recurse
		// on the same active list.
		TArray<FActiveAnimNotifyState> EndingStates = static_cast<TArray<FActiveAnimNotifyState>&&>(InOutActive);
		InOutActive.Empty();
		for (INT32 ActiveIndex = 0; ActiveIndex < EndingStates.Num(); ActiveIndex++)
		{
			FAnimNotifyEvent& Event = EndingStates[ActiveIndex].Event;
			if (Event.CachedNotify)
			{
				Event.CachedNotify->NotifyEnd(InAnimInstance, Event);
			}
			InAnimInstance.OnAnimNotify.Broadcast(Event, EAnimNotifyPhase::StateEnd);
		}
	}


}
