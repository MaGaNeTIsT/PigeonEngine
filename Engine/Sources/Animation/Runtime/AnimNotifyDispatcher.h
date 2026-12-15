#pragma once

#include <Animation/Runtime/AnimationNotify.h>

namespace PigeonEngine
{

	class EAnimInstance;
	class EAnimMontageInstance;
	class EAnimationClipPlayer;
	class FAnimGraphRuntime;

	/*
	* Owns the instance-level notify state windows and the dispatch helpers. Montage layers keep
	* their own active lists on EAnimMontageInstance; those are passed in by the caller.
	*/
	class FAnimNotifyDispatcher
	{
	public:
		void DispatchNotifies(EAnimInstance& InAnimInstance, const EAnimationClipPlayer& InPlayer);
		void DispatchMontageSectionNotifies(EAnimInstance& InAnimInstance, EAnimMontageInstance& InMontageInstance);
		void DispatchGraphNotifies(EAnimInstance& InAnimInstance, FAnimGraphRuntime& InGraphRuntime
			, UINT32 InGraphGeneration, FLOAT InDeltaSeconds);
		void ClearGraphNotifyStates(EAnimInstance& InAnimInstance);
		void UpdateNotifyStates(EAnimInstance& InAnimInstance, TArray<FActiveAnimNotifyState>& InOutActive
			, const TArray<FAnimNotifyEvent>& InNotifies, const EAnimationClipPlayer& InPlayer
			, BOOL32 InIsAdvanced, FLOAT InDeltaSeconds, BOOL32 InIsAllowOpenNew = TRUE);
		void EndNotifyStates(EAnimInstance& InAnimInstance, TArray<FActiveAnimNotifyState>& InOutActive);

	public:
		TArray<FActiveAnimNotifyState>	ActiveBaseNotifyStates;
		TArray<FActiveAnimNotifyState>	PreviousBaseNotifyStates;
		TMap<const EAnimationClipPlayer*, TArray<FActiveAnimNotifyState>> GraphNotifyStates;
	};

}
