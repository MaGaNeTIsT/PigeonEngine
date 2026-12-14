#pragma once

#include <CoreMinimal.h>
#include <Animation/Core/AnimationTypes.h>

namespace PigeonEngine
{

	class ESkeleton;
	struct FAnimRootMotionDelta;

	PE_NODISCARD BOOL32 ResolveFootLockChain(const ESkeleton& InSkeleton, INT32 InEndBoneIndex
		, INT32& OutUpperBoneIndex, INT32& OutLowerBoneIndex, INT32& OutEndBoneIndex);

	// Keeps a component-space foot target stationary while the component applies root motion.
	void AdvanceFootLockTarget(Vector3& InOutTarget, const FAnimRootMotionDelta& InRootMotion);

	// Foot placement: returns TRUE and the ground height when the sample is inside the step
	// budget. Out-of-budget samples are ignored so a foot cannot snap to a distant floor.
	PE_NODISCARD BOOL32 ResolveFootGroundHeight(FLOAT InReferenceHeight, FLOAT InGroundHeight
		, FLOAT InMaxStep, FLOAT& OutHeight);

	// Foot placement: clamps the pelvis lift derived from grounded feet to the recipe budget.
	PE_NODISCARD FLOAT ResolveFootPlacementPelvisOffset(FLOAT InDesiredOffset, FLOAT InMaxOffset);

	// Foot placement: shortest rotation from the foot up axis to the ground normal, capped at
	// InMaxRollRadians. Zero-length inputs return identity instead of producing NaNs.
	PE_NODISCARD Quaternion ResolveFootRollDelta(const Vector3& InFootUpAxis
		, const Vector3& InGroundNormal, FLOAT InMaxRollRadians);

}
