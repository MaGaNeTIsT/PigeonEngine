#pragma once

#include <CoreMinimal.h>
#include <Animation/Core/AnimationRootMotion.h>
#include <Animation/Core/AnimationPose.h>

namespace PigeonEngine
{

	/*
	* Root-motion state owned by the instance proxy. Compute extracts the frame delta from the
	* evaluated pose and Apply moves the actor/component; both stay game-thread entry points.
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

		FAnimRootMotionDelta		LastAppliedRootMotionWorld;
		UINT64						AppliedRootMotionVersion = 0u;
		BOOL32						bEnabled = FALSE;
		INT32						BoneIndex = 0;
		EAnimationRootMotionRootLockType	RootMotionRootLock = EAnimationRootMotionRootLockType::ANIMATION_ROOT_LOCK_FIRST_FRAME;
		mutable FAnimRootMotionExtractor	RootMotionExtractor;
		// Initial component world transform for the current root-motion reference. Pose deltas
		// are component-space rigid transforms; converting them through the initial world
		// transform keeps the locked pose equal to the raw clip trajectory multi-frame.
		Matrix4x4					ReferenceComponentWorldMatrix = Matrix4x4::Identity();
		Quaternion					ReferenceComponentWorldRotation = Quaternion::Identity();
		BOOL32						bHasReferenceComponentWorldMatrix = FALSE;
	};

}
