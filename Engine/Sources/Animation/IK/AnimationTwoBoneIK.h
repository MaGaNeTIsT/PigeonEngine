#pragma once

#include <CoreMinimal.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	class FBoneContainer;

	/*
	* Two-bone IK input/output.
	*
	* All locations are in component-local space: Advance converts gameplay world targets with
	* the component's inverse world transform, and the solver only sees pose-local data.
	* Upper -> Lower -> End must be a direct parent chain (hip -> knee -> foot, etc.).
	*/
	struct FTwoBoneIKSettings
	{
	public:
		INT32	UpperBoneIndex = -1;
		INT32	LowerBoneIndex = -1;
		INT32	EndBoneIndex = -1;
		Vector3	TargetLocation = Vector3::Zero();
		Vector3	PoleLocation = Vector3::Zero();
		// Explicit switch: a zero pole vector is a legal authored value, so presence cannot be
		// inferred from the vector itself.
		BOOL32	bUsePole = FALSE;
	};

	struct FTwoBoneIKResult
	{
	public:
		BOOL32		bSolved = FALSE;
		Quaternion	UpperRotation = Quaternion::Identity();
		Quaternion	LowerRotation = Quaternion::Identity();
	};

	class FTwoBoneIKSolver
	{
	public:
		/*
		* Solves the chain against InSettings.TargetLocation and returns the two local
		* rotations. InPose is not modified. The end effector reaches the target when it is
		* within [|L1-L2|, L1+L2]; outside that range it reaches the closest point on the reach
		* sphere.
		*/
		static BOOL32 Solve(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
			, const FTwoBoneIKSettings& InSettings, FTwoBoneIKResult& OutResult);
		// Compact-pose overload. Settings bone indices stay skeleton indices; the container
		// resolves them to compact slots without expanding the pose.
		static BOOL32 Solve(const FBoneContainer& InBoneContainer, const ESkeleton& InSkeleton
			, const TArray<EBoneTransform>& InPose, const FTwoBoneIKSettings& InSettings
			, FTwoBoneIKResult& OutResult);
	};

}
