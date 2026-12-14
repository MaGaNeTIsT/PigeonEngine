#pragma once

#include <CoreMinimal.h>
#include <Animation/Core/AnimationRootMotion.h>
#include <Animation/Core/AnimationPose.h>

namespace PigeonEngine
{

	/*
	* Root-motion state owned separately from the instance. Compute/apply logic still lives on
	* EAnimInstance until the controller extraction is completed; this keeps the extraction
	* incremental and the public API unchanged.
	*/
	class EAnimInstance;

	class FAnimRootMotionController
	{
	public:
		void Reset();
		BOOL32 ConsumeAppliedWorld(FAnimRootMotionDelta& OutDelta, UINT64& InOutConsumedVersion) const;
		void Compute(const EAnimInstance& InAnimInstance, FAnimPose& InOutPose
			, FLOAT InDeltaSeconds, FAnimRootMotionDelta& OutDelta) const;
		void Apply(EAnimInstance& InAnimInstance, const FAnimRootMotionDelta& InDelta);

		FAnimRootMotionDelta		PendingRootMotion;
		FAnimRootMotionDelta		LastAppliedRootMotionWorld;
		UINT64						AppliedRootMotionVersion = 0u;
		BOOL32						bEnabled = FALSE;
		INT32						BoneIndex = 0;
		mutable FAnimRootMotionExtractor	RootMotionExtractor;
	};

}
